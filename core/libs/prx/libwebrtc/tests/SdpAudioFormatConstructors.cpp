#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <set>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

std::set<void*> live;
std::size_t failAfterAllocations = static_cast<std::size_t>(-1);
std::size_t allocationCounter = 0;
void (*onAllocate)() = nullptr;

void* APS5_VABI TestAllocate(std::size_t size) {
    if (onAllocate)
        onAllocate();
    if (allocationCounter >= failAfterAllocations)
        throw std::bad_alloc();
    ++allocationCounter;
    void* pointer = std::malloc(size ? size : 1);
    if (!pointer)
        throw std::bad_alloc();
    live.insert(pointer);
    return pointer;
}

void APS5_VABI TestFree(void* pointer) {
    if (!pointer)
        return;
    if (live.erase(pointer) != 1)
        std::abort();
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
    std::fprintf(stderr, "libwebrtc SdpAudioFormat constructors check failed at line %u\n", location.line());
    std::abort();
}

template<typename TCall>
bool ThrowsInvalid(TCall call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

struct ReadOnlyPage {
    void* address = nullptr;
    std::size_t size = 0;

    explicit ReadOnlyPage(const void* initial = nullptr, std::size_t bytes = 0) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        address = VirtualAlloc(nullptr, 2 * size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(address != nullptr);
        std::memset(address, 0, size);
        if (initial)
            std::memcpy(address, initial, bytes);
        DWORD oldProtect = 0;
        Require(VirtualProtect(address, size, PAGE_READONLY, &oldProtect) != 0);
        Require(VirtualProtect(static_cast<char*>(address) + size, size, PAGE_NOACCESS, &oldProtect) != 0);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        address = mmap(nullptr, 2 * size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(address != MAP_FAILED);
        if (initial)
            std::memcpy(address, initial, bytes);
        Require(mprotect(address, size, PROT_READ) == 0);
        Require(mprotect(static_cast<char*>(address) + size, size, PROT_NONE) == 0);
#endif
    }

    ~ReadOnlyPage() {
#ifdef _WIN32
        VirtualFree(address, 0, MEM_RELEASE);
#else
        munmap(address, 2 * size);
#endif
    }
};

WebRtcStringMapNode* EndNode(WebRtcStringMap& map) {
    return reinterpret_cast<WebRtcStringMapNode*>(&map.root);
}

void InitGuestString(WebRtcGuestString& target, std::string_view text) {
    target.reserved = 0;
    target.size = text.size();
    if (text.size() <= WebRtcGuestStringInlineCapacity) {
        std::memset(target.buffer, 0, sizeof(target.buffer));
        if (!text.empty())
            std::memcpy(target.buffer, text.data(), text.size());
        target.capacity = WebRtcGuestStringInlineCapacity;
        return;
    }
    const std::size_t capacity = text.size() | WebRtcGuestStringInlineCapacity;
    auto* data = static_cast<char*>(GuestStringStorage::Allocate(capacity + 1));
    std::memcpy(data, text.data(), text.size());
    data[text.size()] = '\0';
    target.pointer = data;
    target.capacity = capacity;
}

std::string ReadGuestString(const WebRtcGuestString& value) {
    return std::string(WebRtcGuestStringData(value), value.size);
}

WebRtcStringMapNode* MakeNode(std::string_view key, std::string_view value, bool isBlack) {
    auto* node = new (_Znwm_nid_postfix(sizeof(WebRtcStringMapNode))) WebRtcStringMapNode{};
    node->links.isBlack = isBlack;
    InitGuestString(node->key, key);
    InitGuestString(node->value, value);
    return node;
}

void InitEmptyMap(WebRtcStringMap& map) {
    map.beginNode = EndNode(map);
    map.root = nullptr;
    map.size = 0;
}

void AttachSampleTree(WebRtcStringMap& map) {
    auto* root = MakeNode("minptime", "10", true);
    auto* left = MakeNode("cbr", "1", false);
    auto* right = MakeNode("useinbandfec", "1", false);
    auto* rightChild = MakeNode("very-long-parameter-name-key", std::string(4200, 'x'), true);
    root->links.left = left;
    root->links.right = right;
    root->links.parent = EndNode(map);
    left->links.parent = root;
    right->links.parent = root;
    right->links.right = rightChild;
    rightChild->links.parent = right;
    map.root = root;
    map.beginNode = left;
    map.size = 4;
}

void DestroyMap(WebRtcStringMap& map) {
    WebRtcSdpAudioFormat holder;
    std::memset(&holder, 0, sizeof(holder));
    InitGuestString(holder.name, "");
    holder.parameters = map;
    if (map.size == 0)
        holder.parameters.beginNode = EndNode(holder.parameters);
    else
        holder.parameters.root->links.parent = EndNode(holder.parameters);
    _ZN6webrtc14SdpAudioFormatD1Ev_nid_postfix(&holder);
    InitEmptyMap(map);
}

WebRtcStringView View(std::string_view text) {
    return {text.data(), text.size()};
}

void ConstructPlain(WebRtcSdpAudioFormat* format, WebRtcStringView name, std::int32_t clockrateHz, std::uint64_t numChannels) {
    _ZN6webrtc14SdpAudioFormatC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEim_nid_postfix(format, name, clockrateHz, numChannels);
}

void ConstructCopy(WebRtcSdpAudioFormat* format, WebRtcStringView name, std::int32_t clockrateHz, std::uint64_t numChannels, const WebRtcStringMap* parameters) {
    _ZN6webrtc14SdpAudioFormatC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEimRKNS1_3mapINS1_12basic_stringIcS4_NS1_9allocatorIcEEEESA_NS1_4lessISA_EENS8_INS1_4pairIKSA_SA_EEEEEE_nid_postfix(
        format, name, clockrateHz, numChannels, parameters);
}

void ConstructMove(WebRtcSdpAudioFormat* format, WebRtcStringView name, std::int32_t clockrateHz, std::uint64_t numChannels, WebRtcStringMap* parameters) {
    _ZN6webrtc14SdpAudioFormatC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEimONS1_3mapINS1_12basic_stringIcS4_NS1_9allocatorIcEEEESA_NS1_4lessISA_EENS8_INS1_4pairIKSA_SA_EEEEEE_nid_postfix(
        format, name, clockrateHz, numChannels, parameters);
}

void Destroy(WebRtcSdpAudioFormat& format) {
    _ZN6webrtc14SdpAudioFormatD1Ev_nid_postfix(&format);
}

using ScalarCall = void (APS5_VABI*)(void*, const char*, std::size_t, std::int32_t, std::uint64_t);

void TestPlain() {
    WebRtcSdpAudioFormat format;
    std::memset(&format, 0xcd, sizeof(format));
    errno = 81;
    ConstructPlain(&format, View("opus"), 48000, 2);
    Require(errno == 81);
    Require(ReadGuestString(format.name) == "opus" && format.name.capacity == WebRtcGuestStringInlineCapacity);
    Require(format.name.reserved == 0 && format.name.buffer[4] == '\0');
    Require(format.clockrateHz == 48000 && format.numChannels == 2);
    Require(format.parameters.size == 0 && format.parameters.root == nullptr);
    Require(format.parameters.beginNode == EndNode(format.parameters));
    Destroy(format);

    const std::string longName = "a-codec-name-much-longer-than-fifteen-characters";
    std::memset(&format, 0xcd, sizeof(format));
    ConstructPlain(&format, View(longName), -1, 0);
    Require(ReadGuestString(format.name) == longName);
    Require(format.name.capacity == (longName.size() | WebRtcGuestStringInlineCapacity));
    Require(format.name.pointer[longName.size()] == '\0');
    Require(format.clockrateHz == -1 && format.numChannels == 0);
    Destroy(format);

    std::memset(&format, 0xcd, sizeof(format));
    ConstructPlain(&format, {nullptr, 0}, 8000, 1);
    Require(format.name.size == 0 && format.name.buffer[0] == '\0');
    Destroy(format);

    std::memset(&format, 0xcd, sizeof(format));
    const auto raw = reinterpret_cast<ScalarCall>(&_ZN6webrtc14SdpAudioFormatC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEim_nid_postfix);
    raw(&format, "PCMU-and-more", 4, 8000, 1);
    Require(ReadGuestString(format.name) == "PCMU" && format.clockrateHz == 8000 && format.numChannels == 1);
    Destroy(format);
    Require(live.empty());
}

void TestCopyParameters() {
    WebRtcStringMap source;
    InitEmptyMap(source);
    AttachSampleTree(source);
    const auto* sourceRoot = source.root;

    WebRtcSdpAudioFormat format;
    std::memset(&format, 0xcd, sizeof(format));
    errno = 82;
    ConstructCopy(&format, View("opus"), 48000, 2, &source);
    Require(errno == 82);
    Require(ReadGuestString(format.name) == "opus" && format.clockrateHz == 48000 && format.numChannels == 2);
    Require(format.parameters.size == 4 && format.parameters.root != sourceRoot);
    Require(format.parameters.root->links.parent == EndNode(format.parameters));
    Require(format.parameters.beginNode == format.parameters.root->links.left);
    Require(ReadGuestString(format.parameters.beginNode->key) == "cbr");
    Require(ReadGuestString(format.parameters.root->links.right->links.right->value) == std::string(4200, 'x'));
    Require(source.root == sourceRoot && source.size == 4 && source.root->links.parent == EndNode(source));

    WebRtcStringMap empty;
    InitEmptyMap(empty);
    WebRtcSdpAudioFormat plain;
    std::memset(&plain, 0xcd, sizeof(plain));
    ConstructCopy(&plain, View("G722"), 8000, 1, &empty);
    Require(plain.parameters.size == 0 && plain.parameters.root == nullptr && plain.parameters.beginNode == EndNode(plain.parameters));
    Require(empty.beginNode == EndNode(empty));

    Destroy(format);
    Destroy(plain);
    DestroyMap(source);
    Require(live.empty());
}

void TestMoveParameters() {
    WebRtcStringMap source;
    InitEmptyMap(source);
    AttachSampleTree(source);
    auto* const root = source.root;
    auto* const begin = source.beginNode;
    const auto before = live;
    const std::size_t allocationsBefore = allocationCounter;

    WebRtcSdpAudioFormat format;
    std::memset(&format, 0xcd, sizeof(format));
    errno = 83;
    ConstructMove(&format, View("opus"), 48000, 2, &source);
    Require(errno == 83);
    Require(live == before);
    Require(allocationCounter == allocationsBefore);
    Require(format.parameters.root == root && format.parameters.beginNode == begin && format.parameters.size == 4);
    Require(root->links.parent == EndNode(format.parameters));
    Require(source.root == nullptr && source.size == 0 && source.beginNode == EndNode(source));

    WebRtcStringMap empty;
    InitEmptyMap(empty);
    WebRtcSdpAudioFormat plain;
    std::memset(&plain, 0xcd, sizeof(plain));
    ConstructMove(&plain, View("a-long-name-on-the-heap-for-moves"), 16000, 1, &empty);
    Require(ReadGuestString(plain.name) == "a-long-name-on-the-heap-for-moves");
    Require(plain.parameters.size == 0 && plain.parameters.root == nullptr && plain.parameters.beginNode == EndNode(plain.parameters));
    Require(empty.beginNode == EndNode(empty) && empty.root == nullptr && empty.size == 0);

    Destroy(format);
    Destroy(plain);
    Require(live.empty());
}

void TestFailures() {
    ReadOnlyPage readOnly;
    auto* roFormat = static_cast<WebRtcSdpAudioFormat*>(readOnly.address);
    WebRtcStringMap source;
    InitEmptyMap(source);
    AttachSampleTree(source);

    WebRtcStringMap repeated;
    InitEmptyMap(repeated);
    auto* const repeatedRoot = MakeNode("minptime", "10", true);
    auto* const repeatedChild = MakeNode("cbr", "1", false);
    repeatedRoot->links.parent = EndNode(repeated);
    repeatedRoot->links.left = repeatedChild;
    repeatedRoot->links.right = repeatedChild;
    repeatedChild->links.parent = repeatedRoot;
    repeated.root = repeatedRoot;
    repeated.beginNode = repeatedChild;
    repeated.size = 3;

    WebRtcStringMap readOnlyRootMap;
    InitEmptyMap(readOnlyRootMap);
    WebRtcStringMapNode readOnlyRootValue{};
    readOnlyRootValue.links.parent = EndNode(readOnlyRootMap);
    readOnlyRootValue.links.isBlack = true;
    InitGuestString(readOnlyRootValue.key, "ptime");
    InitGuestString(readOnlyRootValue.value, "20");
    ReadOnlyPage readOnlyRoot(&readOnlyRootValue, sizeof(readOnlyRootValue));
    auto* const readOnlyRootNode = static_cast<WebRtcStringMapNode*>(readOnlyRoot.address);
    readOnlyRootMap.root = readOnlyRootNode;
    readOnlyRootMap.beginNode = readOnlyRootNode;
    readOnlyRootMap.size = 1;

    auto* const readOnlyMapRoot = MakeNode("ptime", "20", true);
    const WebRtcStringMap readOnlyMapValue{readOnlyMapRoot, readOnlyMapRoot, 1};
    ReadOnlyPage readOnlyMapPage(&readOnlyMapValue, sizeof(readOnlyMapValue));
    auto* const roMap = static_cast<WebRtcStringMap*>(readOnlyMapPage.address);
    readOnlyMapRoot->links.parent = EndNode(*roMap);

    WebRtcSdpAudioFormat aliased;
    std::memset(&aliased, 0xcd, sizeof(aliased));
    auto* const aliasedRoot = MakeNode("ptime", "20", true);
    aliasedRoot->links.parent = EndNode(aliased.parameters);
    aliased.parameters.beginNode = aliasedRoot;
    aliased.parameters.root = aliasedRoot;
    aliased.parameters.size = 1;
    WebRtcSdpAudioFormat aliasedBefore;
    std::memcpy(&aliasedBefore, &aliased, sizeof(aliased));

    const auto baseline = live;
    WebRtcSdpAudioFormat format;
    std::memset(&format, 0xcd, sizeof(format));
    WebRtcSdpAudioFormat untouched;
    std::memset(&untouched, 0xcd, sizeof(untouched));
    const char* longName = "another-long-name-that-needs-the-heap";
    const WebRtcStringView name{longName, std::strlen(longName)};
    const WebRtcStringView unreadable{static_cast<const char*>(readOnly.address) + readOnly.size, 1};

    errno = 84;
    Require(ThrowsInvalid([&] { ConstructPlain(nullptr, name, 1, 1); }));
    Require(ThrowsInvalid([&] { ConstructPlain(roFormat, name, 1, 1); }));
    Require(ThrowsInvalid([&] { ConstructPlain(&format, {nullptr, 3}, 1, 1); }));
    Require(ThrowsInvalid([&] { ConstructPlain(&format, unreadable, 1, 1); }));
    Require(ThrowsInvalid([&] { ConstructPlain(&format, {unreadable.data - 2, 3}, 1, 1); }));
    Require(ThrowsInvalid([&] { ConstructCopy(&format, name, 1, 1, nullptr); }));
    Require(ThrowsInvalid([&] { ConstructCopy(&aliased, name, 1, 1, &aliased.parameters); }));
    Require(ThrowsInvalid([&] { ConstructMove(&format, name, 1, 1, nullptr); }));
    Require(ThrowsInvalid([&] { ConstructMove(&format, name, 1, 1, roMap); }));
    Require(ThrowsInvalid([&] { ConstructMove(&aliased, name, 1, 1, &aliased.parameters); }));
    Require(std::memcmp(&aliased, &aliasedBefore, sizeof(aliased)) == 0);
    Require(roMap->root == readOnlyMapRoot && roMap->size == 1 && readOnlyMapRoot->links.parent == EndNode(*roMap));
    Require(ThrowsInvalid([&] { ConstructCopy(&format, {nullptr, 3}, 1, 1, &source); }));
    Require(ThrowsInvalid([&] { ConstructMove(&format, {nullptr, 3}, 1, 1, &source); }));
    Require(source.size == 4 && source.root->links.parent == EndNode(source));
    auto* const sourceRoot = source.root;
    auto* const sourceBegin = source.beginNode;
    Require(ThrowsInvalid([&] { ConstructMove(reinterpret_cast<WebRtcSdpAudioFormat*>(sourceRoot), name, 1, 1, &source); }));
    Require(ThrowsInvalid([&] { ConstructMove(reinterpret_cast<WebRtcSdpAudioFormat*>(sourceBegin), name, 1, 1, &source); }));
    Require(ThrowsInvalid([&] { ConstructCopy(reinterpret_cast<WebRtcSdpAudioFormat*>(sourceRoot), name, 1, 1, &source); }));
    Require(ThrowsInvalid([&] { ConstructCopy(reinterpret_cast<WebRtcSdpAudioFormat*>(sourceBegin), name, 1, 1, &source); }));
    Require(source.root == sourceRoot && source.beginNode == sourceBegin && source.size == 4);
    Require(sourceRoot->links.parent == EndNode(source) && sourceRoot->links.left == sourceBegin && sourceBegin->links.parent == sourceRoot);
    source.size = 3;
    Require(ThrowsInvalid([&] { ConstructCopy(&format, name, 1, 1, &source); }));
    Require(ThrowsInvalid([&] { ConstructMove(&format, name, 1, 1, &source); }));
    source.size = 4;
    Require(ThrowsInvalid([&] { ConstructCopy(&format, name, 1, 1, &repeated); }));
    Require(ThrowsInvalid([&] { ConstructMove(&format, name, 1, 1, &repeated); }));
    Require(repeated.root == repeatedRoot && repeated.size == 3 && repeatedRoot->links.parent == EndNode(repeated));
    Require(ThrowsInvalid([&] { ConstructMove(&format, name, 1, 1, &readOnlyRootMap); }));
    Require(readOnlyRootMap.root == readOnlyRootNode && readOnlyRootMap.size == 1);
    Require(readOnlyRootNode->links.parent == EndNode(readOnlyRootMap));
    Require(std::memcmp(&format, &untouched, sizeof(format)) == 0);
    Require(live == baseline);
    Require(errno == 84);

    WebRtcSdpAudioFormat copied;
    std::memset(&copied, 0xcd, sizeof(copied));
    ConstructCopy(&copied, View("opus"), 48000, 2, &readOnlyRootMap);
    Require(copied.parameters.size == 1 && copied.parameters.root != readOnlyRootNode);
    Require(ReadGuestString(copied.parameters.root->value) == "20");
    Destroy(copied);
    Require(live == baseline);

    bool threw = false;
    failAfterAllocations = allocationCounter + 3;
    try {
        ConstructCopy(&format, name, 1, 1, &source);
    } catch (const std::bad_alloc&) {
        threw = true;
    }
    failAfterAllocations = static_cast<std::size_t>(-1);
    Require(threw);
    Require(live == baseline);
    Require(std::memcmp(&format, &untouched, sizeof(format)) == 0);

    DestroyMap(source);
    DestroyMap(aliased.parameters);
    _ZdlPv_nid_postfix(readOnlyMapRoot);
    _ZdlPv_nid_postfix(repeatedChild);
    _ZdlPv_nid_postfix(repeatedRoot);
    Require(live.empty());
}

#ifdef _WIN32
constexpr std::size_t OwnedBlockBytes = 0x10000;
unsigned char* ownedBlock = nullptr;
std::int32_t armProbes = 0;
std::int32_t armedProbes = 0;

bool ArmOwnedBlock() {
    std::uint64_t word = 0;
    return GuestArena::GuestArenaArmOwned_nid_no_patch(reinterpret_cast<std::uintptr_t>(ownedBlock), OwnedBlockBytes, &word, 1, 1);
}

void ProbeArm() {
    ++armProbes;
    if (ArmOwnedBlock())
        ++armedProbes;
}

WebRtcSdpAudioFormat* ArmedFormat() {
    auto* format = reinterpret_cast<WebRtcSdpAudioFormat*>(ownedBlock + 64);
    std::memset(format, 0xcd, sizeof(*format));
    Require(ArmOwnedBlock());
    armProbes = 0;
    armedProbes = 0;
    return format;
}

void TestHeldWrites() {
    if (!GuestArena::GuestArenaWriteWatched_nid_postfix())
        return;
    ownedBlock = static_cast<unsigned char*>(GuestArena::GuestArenaAllocate_nid_postfix(OwnedBlockBytes, OwnedBlockBytes));
    Require(ownedBlock != nullptr);
    GuestArena::GuestArenaCommit_nid_postfix(ownedBlock, OwnedBlockBytes, PAGE_READWRITE, OwnedBlockBytes);
    const WebRtcStringView name = View("a-long-name-that-the-guest-heap-holds");
    WebRtcStringMap source;
    InitEmptyMap(source);
    AttachSampleTree(source);
    onAllocate = ProbeArm;
    WebRtcSdpAudioFormat* format = ArmedFormat();
    ConstructPlain(format, name, 48000, 2);
    Require(armProbes > 0 && armedProbes == 0);
    Destroy(*format);
    format = ArmedFormat();
    ConstructCopy(format, View("opus"), 48000, 2, &source);
    Require(armProbes > 0 && armedProbes == 0);
    Require(format->parameters.size == 4 && format->parameters.root != source.root);
    Destroy(*format);
    format = ArmedFormat();
    ConstructMove(format, name, 48000, 2, &source);
    Require(armProbes > 0 && armedProbes == 0);
    Require(format->parameters.size == 4 && source.size == 0);
    onAllocate = nullptr;
    Destroy(*format);
    Require(live.empty());
    GuestArena::GuestArenaReset_nid_postfix(ownedBlock, OwnedBlockBytes);
    GuestArena::GuestArenaRelease_nid_postfix(ownedBlock, OwnedBlockBytes);
    ownedBlock = nullptr;
}
#endif

}

int main() {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestPlain();
    TestCopyParameters();
    TestMoveParameters();
    TestFailures();
#ifdef _WIN32
    TestHeldWrites();
#endif
    std::puts("libwebrtc SdpAudioFormat constructors tests passed");
    return 0;
}
