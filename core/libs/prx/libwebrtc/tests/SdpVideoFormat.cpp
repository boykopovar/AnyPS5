#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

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

void* APS5_VABI TestAllocate(std::size_t size) {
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
    std::fprintf(stderr, "libwebrtc SdpVideoFormat check failed at line %u\n", location.line());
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

    ReadOnlyPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        address = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(address != nullptr);
        std::memset(address, 0, size);
        DWORD oldProtect = 0;
        Require(VirtualProtect(address, size, PAGE_READONLY, &oldProtect) != 0);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        address = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(address != MAP_FAILED);
        Require(mprotect(address, size, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyPage() {
        if (!address)
            return;
#ifdef _WIN32
        VirtualFree(address, 0, MEM_RELEASE);
#else
        munmap(address, size);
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
    const std::size_t cap = text.size() | WebRtcGuestStringInlineCapacity;
    auto* data = static_cast<char*>(GuestStringStorage::Allocate(cap + 1));
    std::memcpy(data, text.data(), text.size());
    data[text.size()] = '\0';
    target.pointer = data;
    target.capacity = cap;
}

std::string ReadGuestString(const WebRtcGuestString& value) {
    return std::string(WebRtcGuestStringData(value), value.size);
}

WebRtcStringMapNode* MakeNode(std::string_view key, std::string_view value, bool isBlack) {
    auto* storage = _Znwm_nid_postfix(sizeof(WebRtcStringMapNode));
    auto* node = new (storage) WebRtcStringMapNode{};
    node->links.isBlack = isBlack;
    InitGuestString(node->key, key);
    InitGuestString(node->value, value);
    return node;
}

void InitEmptyVideoFormat(WebRtcSdpVideoFormat& format, std::string_view name) {
    std::memset(&format, 0xee, sizeof(format));
    InitGuestString(format.name, name);
    format.parameters.beginNode = EndNode(format.parameters);
    format.parameters.root = nullptr;
    format.parameters.size = 0;
    format.scalabilityModes.sizeAndIsAllocated = 0;
}

void AttachVideoParameters(WebRtcSdpVideoFormat& format) {
    auto* root = MakeNode("profile-id", "0", true);
    auto* right = MakeNode("x-long-parameter", std::string(60, 'p'), false);
    root->links.right = right;
    root->links.parent = EndNode(format.parameters);
    right->links.parent = root;
    format.parameters.root = root;
    format.parameters.beginNode = root;
    format.parameters.size = 2;
}

void SetInlineModes(WebRtcSdpVideoFormat& format, std::initializer_list<std::uint8_t> modes) {
    std::memset(format.scalabilityModes.inlined, 0x5a, sizeof(format.scalabilityModes.inlined));
    std::size_t index = 0;
    for (const std::uint8_t mode : modes) format.scalabilityModes.inlined[index++] = mode;
    format.scalabilityModes.sizeAndIsAllocated = static_cast<std::uint64_t>(modes.size()) << 1;
}

void SetAllocatedModes(WebRtcSdpVideoFormat& format, std::uint64_t count, std::uint64_t capacity) {
    auto* data = static_cast<std::uint8_t*>(GuestStringStorage::Allocate(capacity));
    for (std::uint64_t index = 0; index < capacity; ++index) data[index] = static_cast<std::uint8_t>(index % 34);
    format.scalabilityModes.allocated.data = data;
    format.scalabilityModes.allocated.capacity = capacity;
    format.scalabilityModes.sizeAndIsAllocated = (count << 1) | 1;
}

void TestVideoFormatCopyAndMove() {
    WebRtcSdpVideoFormat source;
    InitEmptyVideoFormat(source, "VP9-with-a-name-longer-than-fifteen");
    AttachVideoParameters(source);
    SetInlineModes(source, {1, 5, 9});

    WebRtcSdpVideoFormat copied;
    std::memset(&copied, 0xcd, sizeof(copied));
    errno = 51;
    _ZN6webrtc14SdpVideoFormatC1ERKS0__nid_postfix(&copied, &source);
    Require(errno == 51);
    Require(ReadGuestString(copied.name) == "VP9-with-a-name-longer-than-fifteen");
    Require(copied.name.pointer != source.name.pointer);
    Require(copied.parameters.size == 2 && copied.parameters.root != source.parameters.root);
    Require(copied.parameters.root->links.parent == EndNode(copied.parameters));
    Require(copied.parameters.beginNode == copied.parameters.root);
    Require(ReadGuestString(copied.parameters.root->key) == "profile-id");
    Require(ReadGuestString(copied.parameters.root->links.right->value) == std::string(60, 'p'));
    Require(std::memcmp(&copied.scalabilityModes, &source.scalabilityModes, sizeof(source.scalabilityModes)) == 0);

    const auto liveBeforeMove = live;
    const auto* originalRoot = source.parameters.root;
    const char* originalName = source.name.pointer;
    const WebRtcScalabilityModeVector originalModes = source.scalabilityModes;
    WebRtcSdpVideoFormat moved;
    std::memset(&moved, 0xcd, sizeof(moved));
    errno = 52;
    _ZN6webrtc14SdpVideoFormatC1EOS0__nid_postfix(&moved, &source);
    Require(errno == 52);
    Require(live == liveBeforeMove);
    Require(moved.name.pointer == originalName && ReadGuestString(moved.name) == "VP9-with-a-name-longer-than-fifteen");
    Require(moved.parameters.size == 2 && moved.parameters.root == originalRoot);
    Require(moved.parameters.root->links.parent == EndNode(moved.parameters));
    Require(std::memcmp(&moved.scalabilityModes, &originalModes, sizeof(originalModes)) == 0);
    Require(source.name.size == 0 && source.name.capacity == WebRtcGuestStringInlineCapacity);
    Require(source.parameters.size == 0 && source.parameters.root == nullptr);
    Require(source.parameters.beginNode == EndNode(source.parameters));
    Require(source.scalabilityModes.sizeAndIsAllocated == 0);
    Require(std::memcmp(source.scalabilityModes.inlined, originalModes.inlined, sizeof(originalModes.inlined)) == 0);

    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&source);
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&copied);
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&moved);
    Require(live.empty());
}

void TestVideoFormatScalabilityModes() {
    WebRtcSdpVideoFormat empty;
    InitEmptyVideoFormat(empty, "AV1");
    WebRtcSdpVideoFormat copied;
    std::memset(&copied, 0xcd, sizeof(copied));
    _ZN6webrtc14SdpVideoFormatC1ERKS0__nid_postfix(&copied, &empty);
    Require(ReadGuestString(copied.name) == "AV1" && copied.parameters.size == 0);
    Require(copied.parameters.beginNode == EndNode(copied.parameters));
    Require(copied.scalabilityModes.sizeAndIsAllocated == 0);
    for (const std::uint8_t byte : copied.scalabilityModes.inlined) Require(byte == 0xcd);
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&copied);

    WebRtcSdpVideoFormat full;
    InitEmptyVideoFormat(full, "AV1");
    std::memset(full.scalabilityModes.inlined, 0, sizeof(full.scalabilityModes.inlined));
    for (std::size_t index = 0; index < WebRtcScalabilityModeCount; ++index) full.scalabilityModes.inlined[index] = static_cast<std::uint8_t>(index);
    full.scalabilityModes.sizeAndIsAllocated = WebRtcScalabilityModeCount << 1;
    std::memset(&copied, 0xcd, sizeof(copied));
    _ZN6webrtc14SdpVideoFormatC1ERKS0__nid_postfix(&copied, &full);
    Require(std::memcmp(&copied.scalabilityModes, &full.scalabilityModes, sizeof(full.scalabilityModes)) == 0);
    Require(live.empty());
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&copied);
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&full);

    for (const auto& [count, capacity, expectedCapacity] :
         {std::array<std::uint64_t, 3>{70, 100, 70}, std::array<std::uint64_t, 3>{10, 136, 68},
          std::array<std::uint64_t, 3>{68, 68, 68}, std::array<std::uint64_t, 3>{5000, 5000, 5000}}) {
        WebRtcSdpVideoFormat heap;
        InitEmptyVideoFormat(heap, "H264");
        SetAllocatedModes(heap, count, capacity);
        std::memset(&copied, 0xcd, sizeof(copied));
        _ZN6webrtc14SdpVideoFormatC1ERKS0__nid_postfix(&copied, &heap);
        Require(copied.scalabilityModes.sizeAndIsAllocated == heap.scalabilityModes.sizeAndIsAllocated);
        Require(copied.scalabilityModes.allocated.data != heap.scalabilityModes.allocated.data);
        Require(copied.scalabilityModes.allocated.capacity == expectedCapacity);
        Require(std::memcmp(copied.scalabilityModes.allocated.data, heap.scalabilityModes.allocated.data, count) == 0);

        const auto liveBeforeMove = live;
        std::uint8_t* const heapData = heap.scalabilityModes.allocated.data;
        WebRtcSdpVideoFormat moved;
        std::memset(&moved, 0xcd, sizeof(moved));
        _ZN6webrtc14SdpVideoFormatC1EOS0__nid_postfix(&moved, &heap);
        Require(live == liveBeforeMove);
        Require(moved.scalabilityModes.allocated.data == heapData && moved.scalabilityModes.allocated.capacity == capacity);
        Require(moved.scalabilityModes.sizeAndIsAllocated == ((count << 1) | 1));
        Require(heap.scalabilityModes.sizeAndIsAllocated == 0);
        _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&heap);
        _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&moved);
        _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&copied);
        Require(live.empty());
    }

    WebRtcSdpVideoFormat emptyHeap;
    InitEmptyVideoFormat(emptyHeap, "H265");
    SetAllocatedModes(emptyHeap, 0, 68);
    std::memset(&copied, 0xcd, sizeof(copied));
    const auto liveBeforeCopy = live;
    _ZN6webrtc14SdpVideoFormatC1ERKS0__nid_postfix(&copied, &emptyHeap);
    Require(live == liveBeforeCopy);
    Require(copied.scalabilityModes.sizeAndIsAllocated == 0);
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&copied);
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&emptyHeap);
    Require(emptyHeap.scalabilityModes.sizeAndIsAllocated == 0);
    Require(live.empty());
}

void TestVideoFormatAllocationFailure() {
    WebRtcSdpVideoFormat source;
    InitEmptyVideoFormat(source, "VP9-with-a-name-longer-than-fifteen");
    AttachVideoParameters(source);
    SetAllocatedModes(source, 70, 70);
    const auto liveBaseline = live;
    std::size_t successes = 0;
    for (std::size_t allowed = 0; allowed < 8 && successes == 0; ++allowed) {
        WebRtcSdpVideoFormat copied;
        std::memset(&copied, 0xcd, sizeof(copied));
        bool threw = false;
        failAfterAllocations = allocationCounter + allowed;
        try {
            _ZN6webrtc14SdpVideoFormatC1ERKS0__nid_postfix(&copied, &source);
        } catch (const std::bad_alloc&) {
            threw = true;
        }
        failAfterAllocations = static_cast<std::size_t>(-1);
        if (threw) {
            Require(live == liveBaseline);
            Require(copied.scalabilityModes.sizeAndIsAllocated == 0xcdcdcdcdcdcdcdcdull);
            continue;
        }
        Require(allowed == 6);
        ++successes;
        _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&copied);
        Require(live == liveBaseline);
    }
    Require(successes == 1);
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&source);
    Require(live.empty());
}

void TestVideoFormatInvalid() {
    WebRtcSdpVideoFormat valid;
    InitEmptyVideoFormat(valid, "VP8");
    SetInlineModes(valid, {2});
    WebRtcSdpVideoFormat target;
    std::memset(&target, 0xcd, sizeof(target));
    const ReadOnlyPage readOnly;
    auto* const readOnlyFormat = static_cast<WebRtcSdpVideoFormat*>(readOnly.address);

    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatC1ERKS0__nid_postfix(nullptr, &valid); }));
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatC1ERKS0__nid_postfix(&target, nullptr); }));
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatC1ERKS0__nid_postfix(readOnlyFormat, &valid); }));
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatC1EOS0__nid_postfix(nullptr, &valid); }));
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatC1EOS0__nid_postfix(&target, nullptr); }));
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatC1EOS0__nid_postfix(&valid, &valid); }));
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatC1EOS0__nid_postfix(&target, readOnlyFormat); }));
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(nullptr); }));
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(readOnlyFormat); }));

    valid.scalabilityModes.sizeAndIsAllocated = (WebRtcScalabilityModeCount + 1) << 1;
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatC1ERKS0__nid_postfix(&target, &valid); }));
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatC1EOS0__nid_postfix(&target, &valid); }));
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&valid); }));
    valid.scalabilityModes.allocated.data = nullptr;
    valid.scalabilityModes.allocated.capacity = 8;
    valid.scalabilityModes.sizeAndIsAllocated = (4 << 1) | 1;
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatC1ERKS0__nid_postfix(&target, &valid); }));
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&valid); }));
    std::uint8_t storage[8]{};
    valid.scalabilityModes.allocated.data = storage;
    valid.scalabilityModes.allocated.capacity = 3;
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatC1ERKS0__nid_postfix(&target, &valid); }));
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatC1EOS0__nid_postfix(&target, &valid); }));
    Require(ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&valid); }));
    Require(target.scalabilityModes.sizeAndIsAllocated == 0xcdcdcdcdcdcdcdcdull);

    SetInlineModes(valid, {2});
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&valid);
    Require(live.empty());
}


void InitEmptyMap(WebRtcStringMap& map) {
    map.beginNode = EndNode(map);
    map.root = nullptr;
    map.size = 0;
}

void AttachThreeParameters(WebRtcStringMap& map) {
    auto* root = MakeNode("level-idx", "5", true);
    auto* left = MakeNode("a\xe9-first", "0", false);
    auto* right = MakeNode("x-long-parameter", std::string(60, 'q'), false);
    root->links.left = left;
    root->links.right = right;
    root->links.parent = EndNode(map);
    left->links.parent = root;
    right->links.parent = root;
    map.root = root;
    map.beginNode = left;
    map.size = 3;
}

void FreeMap(WebRtcStringMap& map) {
    WebRtcSdpVideoFormat holder;
    InitEmptyVideoFormat(holder, "");
    if (map.root) {
        holder.parameters = map;
        holder.parameters.root->links.parent = EndNode(holder.parameters);
    }
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&holder);
    InitEmptyMap(map);
}

void FreeString(WebRtcGuestString& value) {
    if (value.capacity > WebRtcGuestStringInlineCapacity)
        GuestStringStorage::Deallocate(value.pointer, value.capacity + 1);
    InitGuestString(value, "");
}

void FreeModes(WebRtcScalabilityModeVector& modes) {
    if (modes.sizeAndIsAllocated & 1)
        GuestStringStorage::Deallocate(modes.allocated.data, modes.allocated.capacity);
    modes.sizeAndIsAllocated = 0;
}

void RequireSameTree(const WebRtcStringMapNode* copy, const WebRtcStringMapNode* source, const WebRtcStringMapNode* parent) {
    Require((copy == nullptr) == (source == nullptr));
    if (!source)
        return;
    Require(copy != source && copy->links.parent == parent);
    Require(copy->links.isBlack == source->links.isBlack);
    Require(ReadGuestString(copy->key) == ReadGuestString(source->key));
    Require(ReadGuestString(copy->value) == ReadGuestString(source->value));
    if (source->key.capacity > WebRtcGuestStringInlineCapacity)
        Require(copy->key.pointer != source->key.pointer);
    if (source->value.capacity > WebRtcGuestStringInlineCapacity)
        Require(copy->value.pointer != source->value.pointer);
    RequireSameTree(copy->links.left, source->links.left, copy);
    RequireSameTree(copy->links.right, source->links.right, copy);
}

void TestVideoFormatConstructor() {
    WebRtcGuestString name;
    InitGuestString(name, "H264-with-a-name-longer-than-fifteen");
    WebRtcStringMap parameters;
    InitEmptyMap(parameters);
    AttachThreeParameters(parameters);
    WebRtcSdpVideoFormat modesHolder;
    InitEmptyVideoFormat(modesHolder, "");
    SetInlineModes(modesHolder, {0, 7, 33});
    const WebRtcScalabilityModeVector modes = modesHolder.scalabilityModes;

    const WebRtcGuestString nameBefore = name;
    const WebRtcStringMap parametersBefore = parameters;
    const auto liveBefore = live;
    WebRtcSdpVideoFormat format;
    std::memset(&format, 0xcd, sizeof(format));
    errno = 53;
    _ZN6webrtc14SdpVideoFormatC1ERKNSt8__sce_v212basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEERKNS1_3mapIS7_S7_NS1_4lessIS7_EENS5_INS1_4pairIS8_S7_EEEEEERKN4absl13InlinedVectorINS_15ScalabilityModeELm34ENS5_ISL_EEEE_nid_postfix(&format, &name, &parameters, &modes);
    Require(errno == 53);
    Require(std::memcmp(&name, &nameBefore, sizeof(name)) == 0);
    Require(std::memcmp(&parameters, &parametersBefore, sizeof(parameters)) == 0);
    Require(live.size() == liveBefore.size() + 6);
    Require(ReadGuestString(format.name) == "H264-with-a-name-longer-than-fifteen");
    Require(format.name.pointer != name.pointer && format.name.capacity == 47 && format.name.reserved == 0);
    Require(format.parameters.size == 3);
    RequireSameTree(format.parameters.root, parameters.root, EndNode(format.parameters));
    Require(format.parameters.beginNode == format.parameters.root->links.left);
    Require(std::memcmp(&format.scalabilityModes, &modes, sizeof(modes)) == 0);
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&format);
    Require(live == liveBefore);

    WebRtcSdpVideoFormat source;
    InitEmptyVideoFormat(source, "VP9-with-a-name-longer-than-fifteen");
    AttachVideoParameters(source);
    SetAllocatedModes(source, 10, 136);
    std::memset(&format, 0xcd, sizeof(format));
    _ZN6webrtc14SdpVideoFormatC1ERKNSt8__sce_v212basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEERKNS1_3mapIS7_S7_NS1_4lessIS7_EENS5_INS1_4pairIS8_S7_EEEEEERKN4absl13InlinedVectorINS_15ScalabilityModeELm34ENS5_ISL_EEEE_nid_postfix(&format, &source.name, &source.parameters, &source.scalabilityModes);
    Require(ReadGuestString(format.name) == "VP9-with-a-name-longer-than-fifteen");
    RequireSameTree(format.parameters.root, source.parameters.root, EndNode(format.parameters));
    Require(format.parameters.size == 2 && format.parameters.beginNode == format.parameters.root);
    Require(format.scalabilityModes.sizeAndIsAllocated == ((10 << 1) | 1));
    Require(format.scalabilityModes.allocated.data != source.scalabilityModes.allocated.data);
    Require(format.scalabilityModes.allocated.capacity == 68);
    Require(std::memcmp(format.scalabilityModes.allocated.data, source.scalabilityModes.allocated.data, 10) == 0);
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&format);
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&source);

    WebRtcGuestString shortName;
    InitGuestString(shortName, "VP8");
    WebRtcStringMap empty;
    InitEmptyMap(empty);
    WebRtcScalabilityModeVector noModes;
    std::memset(&noModes, 0x77, sizeof(noModes));
    noModes.sizeAndIsAllocated = 0;
    std::memset(&format, 0xcd, sizeof(format));
    _ZN6webrtc14SdpVideoFormatC1ERKNSt8__sce_v212basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEERKNS1_3mapIS7_S7_NS1_4lessIS7_EENS5_INS1_4pairIS8_S7_EEEEEERKN4absl13InlinedVectorINS_15ScalabilityModeELm34ENS5_ISL_EEEE_nid_postfix(&format, &shortName, &empty, &noModes);
    Require(ReadGuestString(format.name) == "VP8" && format.name.capacity == WebRtcGuestStringInlineCapacity);
    Require(format.parameters.size == 0 && format.parameters.root == nullptr);
    Require(format.parameters.beginNode == EndNode(format.parameters));
    Require(format.scalabilityModes.sizeAndIsAllocated == 0);
    for (const std::uint8_t byte : format.scalabilityModes.inlined) Require(byte == 0xcd);
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&format);

    WebRtcSdpVideoFormat emptyHeap;
    InitEmptyVideoFormat(emptyHeap, "");
    SetAllocatedModes(emptyHeap, 0, 68);
    std::memset(&format, 0xcd, sizeof(format));
    const auto liveBeforeEmpty = live;
    _ZN6webrtc14SdpVideoFormatC1ERKNSt8__sce_v212basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEERKNS1_3mapIS7_S7_NS1_4lessIS7_EENS5_INS1_4pairIS8_S7_EEEEEERKN4absl13InlinedVectorINS_15ScalabilityModeELm34ENS5_ISL_EEEE_nid_postfix(&format, &shortName, &empty, &emptyHeap.scalabilityModes);
    Require(live == liveBeforeEmpty && format.scalabilityModes.sizeAndIsAllocated == 0);
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&format);
    _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&emptyHeap);

    FreeMap(parameters);
    FreeString(name);
    Require(live.empty());
}

void TestVideoFormatConstructorAllocationFailure() {
    WebRtcGuestString name;
    InitGuestString(name, "H264-with-a-name-longer-than-fifteen");
    WebRtcStringMap parameters;
    InitEmptyMap(parameters);
    AttachThreeParameters(parameters);
    WebRtcSdpVideoFormat modesHolder;
    InitEmptyVideoFormat(modesHolder, "");
    SetAllocatedModes(modesHolder, 70, 70);
    const auto liveBaseline = live;
    std::size_t successes = 0;
    for (std::size_t allowed = 0; allowed < 9 && successes == 0; ++allowed) {
        WebRtcSdpVideoFormat format;
        std::memset(&format, 0xcd, sizeof(format));
        bool threw = false;
        failAfterAllocations = allocationCounter + allowed;
        try {
            _ZN6webrtc14SdpVideoFormatC1ERKNSt8__sce_v212basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEERKNS1_3mapIS7_S7_NS1_4lessIS7_EENS5_INS1_4pairIS8_S7_EEEEEERKN4absl13InlinedVectorINS_15ScalabilityModeELm34ENS5_ISL_EEEE_nid_postfix(&format, &name, &parameters, &modesHolder.scalabilityModes);
        } catch (const std::bad_alloc&) {
            threw = true;
        }
        failAfterAllocations = static_cast<std::size_t>(-1);
        if (threw) {
            Require(live == liveBaseline);
            Require(format.scalabilityModes.sizeAndIsAllocated == 0xcdcdcdcdcdcdcdcdull);
            continue;
        }
        Require(allowed == 7);
        ++successes;
        _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(&format);
        Require(live == liveBaseline);
    }
    Require(successes == 1);
    FreeModes(modesHolder.scalabilityModes);
    FreeMap(parameters);
    FreeString(name);
    Require(live.empty());
}

void TestVideoFormatConstructorInvalid() {
    WebRtcGuestString name;
    InitGuestString(name, "AV1");
    WebRtcStringMap parameters;
    InitEmptyMap(parameters);
    WebRtcScalabilityModeVector modes{};
    WebRtcSdpVideoFormat target;
    std::memset(&target, 0xcd, sizeof(target));
    const ReadOnlyPage readOnly;
    auto* const readOnlyFormat = static_cast<WebRtcSdpVideoFormat*>(readOnly.address);
    const auto construct = [&](WebRtcSdpVideoFormat* format, const WebRtcGuestString* n, const WebRtcStringMap* p, const WebRtcScalabilityModeVector* m) {
        return ThrowsInvalid([&] { _ZN6webrtc14SdpVideoFormatC1ERKNSt8__sce_v212basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEERKNS1_3mapIS7_S7_NS1_4lessIS7_EENS5_INS1_4pairIS8_S7_EEEEEERKN4absl13InlinedVectorINS_15ScalabilityModeELm34ENS5_ISL_EEEE_nid_postfix(format, n, p, m); });
    };

    Require(construct(nullptr, &name, &parameters, &modes));
    Require(construct(readOnlyFormat, &name, &parameters, &modes));
    Require(construct(&target, nullptr, &parameters, &modes));
    Require(construct(&target, &name, nullptr, &modes));
    Require(construct(&target, &name, &parameters, nullptr));

    name.size = 16;
    Require(construct(&target, &name, &parameters, &modes));
    InitGuestString(name, "AV1");
    parameters.size = 1;
    Require(construct(&target, &name, &parameters, &modes));
    InitEmptyMap(parameters);
    parameters.beginNode = nullptr;
    Require(construct(&target, &name, &parameters, &modes));
    InitEmptyMap(parameters);
    modes.sizeAndIsAllocated = (WebRtcScalabilityModeCount + 1) << 1;
    Require(construct(&target, &name, &parameters, &modes));
    modes.allocated.data = nullptr;
    modes.allocated.capacity = 8;
    modes.sizeAndIsAllocated = (4 << 1) | 1;
    Require(construct(&target, &name, &parameters, &modes));
    std::uint8_t storage[8]{};
    modes.allocated.data = storage;
    modes.allocated.capacity = 3;
    Require(construct(&target, &name, &parameters, &modes));
    Require(target.scalabilityModes.sizeAndIsAllocated == 0xcdcdcdcdcdcdcdcdull);
    Require(target.name.capacity == 0xcdcdcdcdcdcdcdcdull);
    Require(live.empty());
}

}

int main() {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestVideoFormatCopyAndMove();
    TestVideoFormatScalabilityModes();
    TestVideoFormatAllocationFailure();
    TestVideoFormatInvalid();
    TestVideoFormatConstructor();
    TestVideoFormatConstructorAllocationFailure();
    TestVideoFormatConstructorInvalid();
    std::puts("libwebrtc SdpVideoFormat tests passed");
    return 0;
}
