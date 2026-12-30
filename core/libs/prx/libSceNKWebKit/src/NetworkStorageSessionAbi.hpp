#pragma once

#include "prx/libSceNKWebKit/src/NetworkValueAbi.hpp"
#include "prx/libSceNKWebKit/src/ReturnedPair.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace NKWebKit::NetworkAbi {

inline WtfAbi::StringImpl* DeletedString() {
    return reinterpret_cast<WtfAbi::StringImpl*>(~std::uintptr_t{0});
}

inline const WtfAbi::StringImpl* CheckedDomain(const WtfAbi::StringImpl* domain) {
    if (!domain) throw std::invalid_argument("null WebCore::RegistrableDomain");
    return domain;
}

struct ExactDomainKey {
    using Storage = WtfAbi::String;
    using Key = const WtfAbi::StringImpl*;

    static unsigned Hash(Key key) {
        const unsigned cached = CheckedDomain(key)->hashAndFlags >> 8;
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

struct CaseInsensitiveDomainKey : ExactDomainKey {
    static unsigned Hash(Key key) {
        const auto lowercase = _ZN3WTF10StringImpl23convertToASCIILowercaseEv(CheckedDomain(key));
        return ExactDomainKey::Hash(lowercase.impl);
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
struct CredentialKey {
    struct Storage {
        WtfAbi::String partition;
        TSpace space;
    };
    using Key = const WtfAbi::StringImpl*;

    static bool IsEmpty(const Storage& storage) {
        return !storage.partition.impl && !storage.space.host.impl && !storage.space.realm.impl;
    }
    static bool IsDeleted(const Storage& storage) {
        return storage.partition.impl == DeletedString();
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

struct CompactStringSet {
    WtfAbi::String* table;
    unsigned tableSize;
    unsigned keyCount;
    unsigned tableHash;
    bool willExpand;

    CompactStringSet() : table(nullptr), tableSize(0), keyCount(0), tableHash(0), willExpand(false) {}
    CompactStringSet(const CompactStringSet&) = delete;
    CompactStringSet& operator=(const CompactStringSet&) = delete;
    ~CompactStringSet() {
        Destroy();
    }

    void Destroy() {
        auto* const strings = std::exchange(table, nullptr);
        if (!strings) return;
        for (unsigned index = 0; index < tableSize; ++index) std::destroy_at(strings + index);
        _ZN3WTF8fastFreeEPv(strings);
        tableSize = 0;
        keyCount = 0;
    }
};

template<typename TProbe>
using StringSet = OwnedTable<ExactDomainKey, NoValue, TProbe>;

template<typename TSpace, typename TCredential, typename TOrigins, typename TProbe>
struct CredentialStorageBase {
    OwnedTable<CredentialKey<TSpace>, TCredential, TProbe> protectionSpaceToCredential;
    TOrigins originsWithCredentials;
    OwnedTable<ExactDomainKey, TSpace, TProbe> pathToDefaultProtectionSpace;
};

using LegacyCredentialStorage = CredentialStorageBase<LegacyProtectionSpace, Credential, StringSet<WtfAbi::DoubleHashProbe>, WtfAbi::DoubleHashProbe>;
using CredentialStorageSdk400 = CredentialStorageBase<ProtectionSpaceSdk400, CredentialSdk400, StringSet<WtfAbi::DoubleHashProbe>, WtfAbi::DoubleHashProbe>;
using CredentialStorage = CredentialStorageBase<ProtectionSpace, Credential, StringSet<WtfAbi::DoubleHashProbe>, WtfAbi::DoubleHashProbe>;
using CredentialStorage616 = CredentialStorageBase<ProtectionSpace, Credential, CompactStringSet, QuadraticHashProbe>;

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

using LegacyStorageAccessTables = StorageAccessTables<ExactDomainKey, IdentifierKey, WtfAbi::DoubleHashProbe>;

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
