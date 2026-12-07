#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <set>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

std::set<void*> live;
std::vector<void*> freed;
int allocations = 0;
constexpr std::size_t OwnedBlockBytes = 0x10000;
unsigned char* ownedBlocks = nullptr;
void (*onFree)(void*) = nullptr;

bool InOwnedBlocks(const void* pointer) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    const auto owned = reinterpret_cast<std::uintptr_t>(ownedBlocks);
    return ownedBlocks && address >= owned && address - owned < 2 * OwnedBlockBytes;
}

void* APS5_VABI TestAllocate(std::size_t size) {
    void* pointer = std::malloc(size ? size : 1);
    live.insert(pointer);
    ++allocations;
    return pointer;
}

void APS5_VABI TestFree(void* pointer) {
    if (!pointer)
        return;
    if (onFree)
        onFree(pointer);
    if (InOwnedBlocks(pointer)) {
        freed.push_back(pointer);
        return;
    }
    if (live.erase(pointer) != 1)
        std::abort();
    freed.push_back(pointer);
    std::free(pointer);
}

void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) {
    void* pointer = TestAllocate(count * size);
    std::memset(pointer, 0, count * size);
    return pointer;
}

void* APS5_VABI TestReallocate(void*, std::size_t) { std::abort(); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return TestAllocate(size); }
void* APS5_VABI TestRealign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = TestAllocate(size);
    return 0;
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc RTCConfiguration check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> void RequireInvalidArgument(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, location);
}

constexpr std::size_t GuardSize = 32;

struct alignas(8) Storage {
    unsigned char bytes[sizeof(WebRtcRtcConfiguration) + GuardSize];
};

WebRtcRtcConfiguration* Configuration(Storage& storage) {
    return reinterpret_cast<WebRtcRtcConfiguration*>(storage.bytes);
}

template<typename TValue> TValue At(const Storage& storage, std::size_t offset) {
    TValue value;
    std::memcpy(&value, storage.bytes + offset, sizeof(value));
    return value;
}

void Construct(Storage& storage) {
    std::memset(storage.bytes, 0xCD, sizeof(storage.bytes));
    _ZN6webrtc23PeerConnectionInterface16RTCConfigurationC1Ev_nid_postfix(Configuration(storage));
}

void Destroy(Storage& storage) {
    _ZN6webrtc23PeerConnectionInterface16RTCConfigurationD1Ev_nid_postfix(Configuration(storage));
}

void SetString(WebRtcGuestString& string, const std::string& text) {
    std::memset(&string, 0, sizeof(string));
    if (text.size() <= WebRtcGuestStringInlineCapacity) {
        std::memcpy(string.buffer, text.c_str(), text.size() + 1);
        string.capacity = WebRtcGuestStringInlineCapacity;
    } else {
        string.capacity = text.size() | 15;
        string.pointer = static_cast<char*>(GuestStringStorage::Allocate(string.capacity + 1));
        std::memcpy(string.pointer, text.c_str(), text.size() + 1);
    }
    string.size = text.size();
}

void SetStringVector(WebRtcGuestStringVector& vector, const std::vector<std::string>& texts) {
    vector.begin = static_cast<WebRtcGuestString*>(GuestStringStorage::Allocate(texts.size() * sizeof(WebRtcGuestString)));
    vector.end = vector.begin;
    vector.capacityEnd = vector.begin + texts.size();
    for (const std::string& text : texts)
        SetString(*vector.end++, text);
}

template<typename TVector, typename TElement>
void AllocateVector(TVector& vector, std::size_t size, std::size_t capacity) {
    vector.begin = static_cast<TElement*>(GuestStringStorage::Allocate(capacity * sizeof(TElement)));
    vector.end = vector.begin + size;
    vector.capacityEnd = vector.begin + capacity;
}

void FillServer(WebRtcIceServer& server, const std::string& uri) {
    _ZN6webrtc23PeerConnectionInterface9IceServerC1Ev_nid_postfix(&server);
    SetString(server.uri, uri);
    SetStringVector(server.urls, {uri, "turn:relay.example.org:3478?transport=udp"});
    SetString(server.username, "user");
    SetString(server.password, "a password longer than fifteen");
}

struct FakeIdentity {
    const void* const* vtable;
};

std::vector<const void*> deletedIdentities;

void APS5_VABI UnexpectedIdentityDestructor(void*) {
    Require(false);
}

void APS5_VABI DeleteIdentity(void* identity) {
    deletedIdentities.push_back(identity);
}

const std::array<const void*, 2> IdentityVtable{reinterpret_cast<const void*>(&UnexpectedIdentityDestructor), reinterpret_cast<const void*>(&DeleteIdentity)};

WebRtcRtcCertificate* NewCertificate(std::int32_t refCount, FakeIdentity* identity) {
    auto* certificate = static_cast<WebRtcRtcCertificate*>(_Znwm_nid_postfix(sizeof(WebRtcRtcCertificate)));
    certificate->refCount = refCount;
    certificate->identity = identity;
    return certificate;
}

std::ptrdiff_t FreeIndex(const void* pointer) {
    const auto found = std::find(freed.begin(), freed.end(), pointer);
    Require(found != freed.end());
    return found - freed.begin();
}

void TestDefaults() {
    Storage storage;
    const int before = allocations;
    Construct(storage);
    Require(allocations == before);
    for (std::size_t offset : {0u, 8u, 16u, 40u, 48u, 56u, 216u, 312u, 320u, 328u})
        Require(At<void*>(storage, offset) == nullptr);
    Require(At<std::int32_t>(storage, 24) == 3);
    Require(At<std::int32_t>(storage, 28) == 0);
    Require(At<std::int32_t>(storage, 32) == 1);
    Require(At<std::int32_t>(storage, 64) == 0);
    Require(storage.bytes[68] == 0);
    Require(At<std::int32_t>(storage, 72) == 5);
    Require(storage.bytes[76] == 0);
    Require(At<std::int32_t>(storage, 88) == 0);
    Require(At<std::int32_t>(storage, 92) == 0);
    Require(At<std::int32_t>(storage, 96) == 200);
    Require(storage.bytes[100] == 0);
    Require(At<std::int32_t>(storage, 104) == 0);
    Require(At<std::int32_t>(storage, 108) == -1);
    Require(At<std::int32_t>(storage, 112) == -1);
    Require(At<std::int32_t>(storage, 116) == 0);
    Require(storage.bytes[120] == 0);
    Require(storage.bytes[124] == 1);
    Require(storage.bytes[125] == 0);
    Require(storage.bytes[128] == 1);
    Require(storage.bytes[129] == 0);
    Require(storage.bytes[130] == 1);
    Require(storage.bytes[131] == 0);
    Require(storage.bytes[132] == 0);
    Require(At<std::int32_t>(storage, 136) == 1000);
    Require(storage.bytes[140] == 0);
    Require(At<std::int32_t>(storage, 144) == 5000);
    Require(storage.bytes[148] == 0);
    Require(At<std::int32_t>(storage, 152) == 0);
    Require(storage.bytes[156] == 0);
    Require(storage.bytes[157] == 0);
    Require(storage.bytes[158] == 1);
    Require(storage.bytes[159] == 0);
    for (std::size_t engaged : {84u, 164u, 172u, 180u, 188u, 196u, 204u, 212u, 228u, 242u, 296u, 304u, 360u})
        Require(storage.bytes[engaged] == 0);
    Require(At<std::int32_t>(storage, 232) == 1);
    Require(storage.bytes[236] == 0);
    Require(storage.bytes[243] == 1);
    Require(At<std::uint64_t>(storage, 248) == 0);
    Require(storage.bytes[256] == 0);
    Require(At<std::uint64_t>(storage, 272) == 0);
    Require(At<std::uint64_t>(storage, 280) == 15);
    Require(storage.bytes[288] == 0);
    Require(At<std::int32_t>(storage, 308) == 0);
    Require(At<std::int32_t>(storage, 336) == 0);
    Require(At<std::int32_t>(storage, 340) == 0);
    Require(At<std::uint32_t>(storage, 344) == 0);
    for (std::size_t offset = sizeof(WebRtcRtcConfiguration); offset < sizeof(storage.bytes); ++offset)
        Require(storage.bytes[offset] == 0xCD);

    const WebRtcRtcConfiguration& configuration = *Configuration(storage);
    Require(configuration.mediaConfig.enableDscp && configuration.mediaConfig.video.enableCpuAdaptation);
    Require(!configuration.mediaConfig.video.suspendBelowMinBitrate && configuration.mediaConfig.video.enablePrerendererSmoothing);
    Require(!configuration.mediaConfig.video.periodicAlrBandwidthProbing && !configuration.mediaConfig.video.experimentCpuLoadEstimator);
    Require(!configuration.mediaConfig.video.enableSendPacketBatching);
    Require(!configuration.cryptoOptions.engaged && !configuration.pacerBurstInterval.engaged);
    Require(configuration.turnLoggingId.size == 0 && configuration.turnLoggingId.buffer[0] == '\0');

    freed.clear();
    Destroy(storage);
    Require(freed.empty());
    Require(live.empty());
}

void TestDestroyPopulated() {
    Storage storage;
    Construct(storage);
    WebRtcRtcConfiguration& configuration = *Configuration(storage);

    AllocateVector<WebRtcIceServerVector, WebRtcIceServer>(configuration.servers, 2, 3);
    FillServer(configuration.servers.begin[0], "stun:first.example.org:19302");
    FillServer(configuration.servers.begin[1], "turns:second.example.org:5349?transport=tcp");
    void* const firstUri = configuration.servers.begin[0].uri.pointer;
    void* const secondUri = configuration.servers.begin[1].uri.pointer;

    FakeIdentity firstIdentity{IdentityVtable.data()};
    FakeIdentity sharedIdentity{IdentityVtable.data()};
    FakeIdentity lastIdentity{IdentityVtable.data()};
    WebRtcRtcCertificate* first = NewCertificate(1, &firstIdentity);
    WebRtcRtcCertificate* shared = NewCertificate(2, &sharedIdentity);
    WebRtcRtcCertificate* last = NewCertificate(1, &lastIdentity);
    AllocateVector<WebRtcRtcCertificateVector, WebRtcRtcCertificate*>(configuration.certificates, 4, 5);
    configuration.certificates.begin[0] = first;
    configuration.certificates.begin[1] = nullptr;
    configuration.certificates.begin[2] = shared;
    configuration.certificates.begin[3] = last;

    SetString(configuration.turnLoggingId, "a turn logging id longer than fifteen characters");
    void* const turnLoggingId = configuration.turnLoggingId.pointer;

    AllocateVector<WebRtcNetworkMaskVector, WebRtcNetworkMask>(configuration.vpnList, 2, 3);
    std::memset(configuration.vpnList.begin, 0, 2 * sizeof(WebRtcNetworkMask));
    configuration.vpnList.begin[0].address.family = WebRtcAfInet;
    configuration.vpnList.begin[0].prefixLength = 24;
    configuration.vpnList.begin[1].address.family = WebRtcAfInet6;
    configuration.vpnList.begin[1].prefixLength = 64;

    void* const servers = configuration.servers.begin;
    void* const certificates = configuration.certificates.begin;
    void* const vpnList = configuration.vpnList.begin;
    const std::vector<unsigned char> before(storage.bytes, storage.bytes + sizeof(storage.bytes));

    freed.clear();
    deletedIdentities.clear();
    Destroy(storage);

    Require(deletedIdentities.size() == 2);
    Require(deletedIdentities[0] == &lastIdentity && deletedIdentities[1] == &firstIdentity);
    Require(shared->refCount == 1);
    Require(live.size() == 1 && live.count(shared) == 1);
    Require(FreeIndex(vpnList) == 0);
    Require(FreeIndex(turnLoggingId) == 1);
    Require(FreeIndex(last) == 2);
    Require(FreeIndex(first) == 3);
    Require(FreeIndex(certificates) == 4);
    Require(FreeIndex(secondUri) < FreeIndex(firstUri));
    Require(FreeIndex(servers) == static_cast<std::ptrdiff_t>(freed.size()) - 1);
    Require(std::equal(before.begin(), before.end(), storage.bytes));

    _ZdlPv_nid_postfix(shared);
    Require(live.empty());
}

void TestDestroyLargeVectors() {
    Storage storage;
    Construct(storage);
    WebRtcRtcConfiguration& configuration = *Configuration(storage);
    AllocateVector<WebRtcIceServerVector, WebRtcIceServer>(configuration.servers, 1, 20);
    _ZN6webrtc23PeerConnectionInterface9IceServerC1Ev_nid_postfix(configuration.servers.begin);
    AllocateVector<WebRtcRtcCertificateVector, WebRtcRtcCertificate*>(configuration.certificates, 0, 600);
    AllocateVector<WebRtcNetworkMaskVector, WebRtcNetworkMask>(configuration.vpnList, 0, 120);
    Require(reinterpret_cast<std::uintptr_t>(configuration.servers.begin) % GuestStringStorage::AllocationAlignment == 0);
    Destroy(storage);
    Require(live.empty());
}

class Pages {
public:
    explicit Pages(std::size_t count) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        _size = info.dwPageSize != 0 ? info.dwPageSize : 4096u;
        _base = static_cast<unsigned char*>(VirtualAlloc(nullptr, _size * count, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        Require(_base != nullptr);
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        _size = pageSize > 0 ? static_cast<std::size_t>(pageSize) : 4096u;
        void* mapped = mmap(nullptr, _size * count, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        _base = static_cast<unsigned char*>(mapped);
#endif
        _count = count;
    }

    ~Pages() {
#ifdef _WIN32
        VirtualFree(_base, 0, MEM_RELEASE);
#else
        munmap(_base, _size * _count);
#endif
    }

    Pages(const Pages&) = delete;
    Pages& operator=(const Pages&) = delete;

    unsigned char* Page(std::size_t index) const { return _base + index * _size; }

    void Protect(std::size_t index, bool readable) {
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(Page(index), _size, readable ? PAGE_READONLY : PAGE_NOACCESS, &oldProtect) != 0);
#else
        Require(mprotect(Page(index), _size, readable ? PROT_READ : PROT_NONE) == 0);
#endif
    }

private:
    unsigned char* _base = nullptr;
    std::size_t _size = 0;
    std::size_t _count = 0;
};

template<typename TVector, typename TElement>
void SetLargeEmptyVector(TVector& vector, unsigned char* storage) {
    vector.begin = reinterpret_cast<TElement*>(storage);
    vector.end = vector.begin;
    vector.capacityEnd = vector.begin + GuestStringStorage::LargeAllocation / sizeof(TElement) + 1;
}

void TestInvalid() {
    RequireInvalidArgument([] { _ZN6webrtc23PeerConnectionInterface16RTCConfigurationC1Ev_nid_postfix(nullptr); });
    RequireInvalidArgument([] { _ZN6webrtc23PeerConnectionInterface16RTCConfigurationD1Ev_nid_postfix(nullptr); });

    Storage storage;
    Construct(storage);
    WebRtcRtcConfiguration& configuration = *Configuration(storage);
    AllocateVector<WebRtcIceServerVector, WebRtcIceServer>(configuration.servers, 1, 1);
    FillServer(configuration.servers.begin[0], "stun:only.example.org:3478");
    FakeIdentity identity{IdentityVtable.data()};
    WebRtcRtcCertificate* certificate = NewCertificate(1, &identity);
    AllocateVector<WebRtcRtcCertificateVector, WebRtcRtcCertificate*>(configuration.certificates, 1, 1);
    configuration.certificates.begin[0] = certificate;
    SetString(configuration.turnLoggingId, "another turn logging id over fifteen");
    const std::set<void*> allocated = live;
    const WebRtcRtcConfiguration valid = configuration;

    auto requireRejected = [&](auto corrupt, std::source_location location = std::source_location::current()) {
        configuration = valid;
        corrupt(configuration);
        freed.clear();
        deletedIdentities.clear();
        RequireInvalidArgument([&] { Destroy(storage); }, location);
        Require(freed.empty(), location);
        Require(deletedIdentities.empty(), location);
        Require(live == allocated, location);
        Require(certificate->refCount == 1, location);
        valid.certificates.begin[0] = certificate;
    };

    requireRejected([](WebRtcRtcConfiguration& value) { value.servers.end = value.servers.begin - 1; });
    requireRejected([](WebRtcRtcConfiguration& value) {
        value.servers.end = reinterpret_cast<WebRtcIceServer*>(reinterpret_cast<unsigned char*>(value.servers.begin) + 100);
    });
    requireRejected([](WebRtcRtcConfiguration& value) { value.servers.capacityEnd = value.servers.begin; });
    requireRejected([](WebRtcRtcConfiguration& value) { value.servers.begin = nullptr; });
    requireRejected([&](WebRtcRtcConfiguration& value) {
        value.certificates.begin[0] = reinterpret_cast<WebRtcRtcCertificate*>(reinterpret_cast<unsigned char*>(certificate) + 1);
    });
    requireRejected([](WebRtcRtcConfiguration& value) {
        value.certificates.end = reinterpret_cast<WebRtcRtcCertificate**>(reinterpret_cast<unsigned char*>(value.certificates.begin) + 4);
    });
    requireRejected([](WebRtcRtcConfiguration& value) { value.turnLoggingId.capacity = 3; });
    requireRejected([](WebRtcRtcConfiguration& value) { value.turnLoggingId.size = value.turnLoggingId.capacity + 1; });
    requireRejected([](WebRtcRtcConfiguration& value) { value.turnLoggingId.pointer = nullptr; });
    requireRejected([](WebRtcRtcConfiguration& value) {
        value.vpnList.begin = nullptr;
        value.vpnList.end = nullptr;
        value.vpnList.capacityEnd = reinterpret_cast<WebRtcNetworkMask*>(std::uintptr_t{40});
    });

    Pages unreadableHeader(2);
    unreadableHeader.Protect(0, false);
    unsigned char* const afterUnreadable = unreadableHeader.Page(1);
    Pages nullHeader(2);
    unsigned char* const afterNull = nullHeader.Page(1);
    requireRejected([&](WebRtcRtcConfiguration& value) {
        value.turnLoggingId.pointer = reinterpret_cast<char*>(afterUnreadable);
        value.turnLoggingId.capacity = GuestStringStorage::LargeAllocation - 1;
        value.turnLoggingId.size = 0;
    });
    requireRejected([&](WebRtcRtcConfiguration& value) {
        value.turnLoggingId.pointer = reinterpret_cast<char*>(afterNull);
        value.turnLoggingId.capacity = GuestStringStorage::LargeAllocation - 1;
        value.turnLoggingId.size = 0;
    });
    requireRejected([&](WebRtcRtcConfiguration& value) {
        value.turnLoggingId.pointer = reinterpret_cast<char*>(afterNull) + 64;
        value.turnLoggingId.capacity = std::numeric_limits<std::size_t>::max();
        value.turnLoggingId.size = 0;
    });
    requireRejected([&](WebRtcRtcConfiguration& value) {
        SetLargeEmptyVector<WebRtcNetworkMaskVector, WebRtcNetworkMask>(value.vpnList, afterUnreadable);
    });
    requireRejected([&](WebRtcRtcConfiguration& value) {
        SetLargeEmptyVector<WebRtcRtcCertificateVector, WebRtcRtcCertificate*>(value.certificates, afterNull);
    });
    requireRejected([&](WebRtcRtcConfiguration& value) {
        SetLargeEmptyVector<WebRtcIceServerVector, WebRtcIceServer>(value.servers, afterUnreadable);
    });

    WebRtcIceServer& server = valid.servers.begin[0];
    const WebRtcIceServer validServer = server;
    requireRejected([&](WebRtcRtcConfiguration&) { server.username.size = server.username.capacity + 1; });
    server = validServer;
    requireRejected([&](WebRtcRtcConfiguration&) { server.urls.capacityEnd = server.urls.begin; });
    server = validServer;
    char* const firstUrl = server.urls.begin[0].pointer;
    requireRejected([&](WebRtcRtcConfiguration&) { server.urls.begin[0].pointer = nullptr; });
    server.urls.begin[0].pointer = firstUrl;

    Pages readOnlyServer(1);
    std::memcpy(readOnlyServer.Page(0), &validServer, sizeof(validServer));
    readOnlyServer.Protect(0, true);
    requireRejected([&](WebRtcRtcConfiguration& value) {
        value.servers.begin = reinterpret_cast<WebRtcIceServer*>(readOnlyServer.Page(0));
        value.servers.end = value.servers.begin + 1;
        value.servers.capacityEnd = value.servers.end;
    });

    Pages readOnlyUrls(1);
    const std::size_t urlCount = static_cast<std::size_t>(validServer.urls.end - validServer.urls.begin);
    std::memcpy(readOnlyUrls.Page(0), validServer.urls.begin, urlCount * sizeof(WebRtcGuestString));
    readOnlyUrls.Protect(0, true);
    requireRejected([&](WebRtcRtcConfiguration&) {
        server.urls.begin = reinterpret_cast<WebRtcGuestString*>(readOnlyUrls.Page(0));
        server.urls.end = server.urls.begin + urlCount;
        server.urls.capacityEnd = server.urls.end;
    });
    server = validServer;

    Pages readOnlyCertificate(1);
    FakeIdentity readOnlyIdentity{IdentityVtable.data()};
    WebRtcRtcCertificate readOnlyValue{};
    readOnlyValue.refCount = 1;
    readOnlyValue.identity = &readOnlyIdentity;
    std::memcpy(readOnlyCertificate.Page(0), &readOnlyValue, sizeof(readOnlyValue));
    readOnlyCertificate.Protect(0, true);
    requireRejected([&](WebRtcRtcConfiguration& value) {
        value.certificates.begin[0] = reinterpret_cast<WebRtcRtcCertificate*>(readOnlyCertificate.Page(0));
    });

    configuration = valid;
    freed.clear();
    Destroy(storage);
    Require(deletedIdentities.size() == 1 && deletedIdentities[0] == &identity);
    Require(live.empty());
}

#ifdef _WIN32
int armProbes = 0;
int armedProbes = 0;
void* vpnStorage = nullptr;
void* uriStorage = nullptr;

unsigned char* Block(std::size_t index) {
    return ownedBlocks + index * OwnedBlockBytes;
}

bool ArmBlock(std::size_t index) {
    std::uint64_t word = 0;
    return GuestArena::GuestArenaArmOwned_nid_no_patch(reinterpret_cast<std::uintptr_t>(Block(index)), OwnedBlockBytes, &word, 1, 1);
}

void Probe(std::size_t index) {
    ++armProbes;
    if (ArmBlock(index))
        ++armedProbes;
}

void ProbeOnFree(void* pointer) {
    if (pointer == vpnStorage) {
        Probe(0);
        Probe(1);
    }
    if (pointer == uriStorage)
        Probe(1);
}

void TestHeldWrites() {
    if (!GuestArena::GuestArenaWriteWatched_nid_postfix())
        return;
    ownedBlocks = static_cast<unsigned char*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * OwnedBlockBytes, OwnedBlockBytes));
    Require(ownedBlocks != nullptr);
    GuestArena::GuestArenaCommit_nid_postfix(ownedBlocks, 2 * OwnedBlockBytes, PAGE_READWRITE, OwnedBlockBytes);
    Storage storage;
    Construct(storage);
    WebRtcRtcConfiguration& configuration = *Configuration(storage);
    auto* const certificate = reinterpret_cast<WebRtcRtcCertificate*>(Block(0) + 64);
    certificate->refCount = 2;
    certificate->identity = nullptr;
    AllocateVector<WebRtcRtcCertificateVector, WebRtcRtcCertificate*>(configuration.certificates, 1, 1);
    configuration.certificates.begin[0] = certificate;
    auto* const server = reinterpret_cast<WebRtcIceServer*>(Block(1) + 64);
    FillServer(*server, "turns:held.example.org:5349?transport=tcp");
    configuration.servers.begin = server;
    configuration.servers.end = server + 1;
    configuration.servers.capacityEnd = server + 1;
    AllocateVector<WebRtcNetworkMaskVector, WebRtcNetworkMask>(configuration.vpnList, 1, 1);
    std::memset(configuration.vpnList.begin, 0, sizeof(WebRtcNetworkMask));
    vpnStorage = configuration.vpnList.begin;
    uriStorage = server->uri.pointer;
    Require(ArmBlock(0) && ArmBlock(1));
    onFree = ProbeOnFree;
    Destroy(storage);
    onFree = nullptr;
    Require(armProbes == 3 && armedProbes == 0);
    Require(certificate->refCount == 1);
    Require(live.empty());
    GuestArena::GuestArenaReset_nid_postfix(ownedBlocks, 2 * OwnedBlockBytes);
    GuestArena::GuestArenaRelease_nid_postfix(ownedBlocks, 2 * OwnedBlockBytes);
    ownedBlocks = nullptr;
}
#endif

}

int main() {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestDefaults();
    TestDestroyPopulated();
    TestDestroyLargeVectors();
    TestInvalid();
#ifdef _WIN32
    TestHeldWrites();
#endif
    std::puts("webrtc::PeerConnectionInterface::RTCConfiguration tests passed");
    return 0;
}
