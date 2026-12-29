#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/WtfVector.hpp"
#include "prx/libSceNKWebKit/tests/ResourceRequestPrograms.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using NKWebKit::HttpAbi::HTTPHeaderMap;
using NKWebKit::HttpAbi::HTTPHeaderName;
using NKWebKit::WebCoreAbi::FormData;
using NKWebKit::WebCoreAbi::FormDataElement;
using NKWebKit::WebCoreAbi::LegacyResourceRequestBase;
using NKWebKit::WebCoreAbi::ResourceRequestBase;
using NKWebKit::WtfAbi::EmptyStringImpl;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::URL;
using NKWebKit::WtfAbi::Vector;
using ResourceRequestPrograms::ForEachRequestLayout;
using ResourceRequestPrograms::HTTPBody;
using ResourceRequestPrograms::IsolatedCopy;
using ResourceRequestPrograms::IsWebKit610;
using ResourceRequestPrograms::NodeIdentifier;
using ResourceRequestPrograms::SetModificationTime;
using ResourceRequestPrograms::SetNodeIdentifier;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "ResourceRequestBase ops check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

template<class TFunction>
static bool Throws(TFunction function) {
    try {
        function();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

static std::map<void*, std::size_t> guestAllocations;

static void* APS5_VABI Allocate_nid_no_patch(std::size_t size) {
    void* pointer = std::malloc(size);
    if (pointer) guestAllocations[pointer] = size;
    return pointer;
}

static void APS5_VABI Free_nid_no_patch(void* pointer) {
    Require(guestAllocations.erase(pointer) == 1);
    std::free(pointer);
}

static void* APS5_VABI Calloc_nid_no_patch(std::size_t count, std::size_t size) { return std::calloc(count, size); }
static void* APS5_VABI Reallocate_nid_no_patch(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
static void* APS5_VABI Align_nid_no_patch(std::size_t, std::size_t size) { return Allocate_nid_no_patch(size); }
static void* APS5_VABI Realign_nid_no_patch(void* pointer, std::size_t size, std::size_t) { return Reallocate_nid_no_patch(pointer, size); }
static int APS5_VABI PosixAlign_nid_no_patch(void** pointer, std::size_t alignment, std::size_t size) {
    *pointer = Align_nid_no_patch(alignment, size);
    return *pointer ? 0 : 12;
}

static StringImpl Make(const char* text) {
    return StringImpl{2, static_cast<unsigned>(std::strlen(text)), text, 4};
}

static std::string Text(const String& value) {
    if (!value.impl) return "<null>";
    Require((value.impl->hashAndFlags & 4) != 0);
    return std::string(static_cast<const char*>(value.impl->data), value.impl->length);
}

static std::string TextOf(const StringImpl* impl) {
    if (!impl) return "<null>";
    Require((impl->hashAndFlags & 4) != 0);
    return std::string(static_cast<const char*>(impl->data), impl->length);
}

static HTTPHeaderMap& Headers(auto& request) {
    return *reinterpret_cast<HTTPHeaderMap*>(&request.httpHeaderFields);
}

static Vector<String>& FallbackArray(auto& request) {
    return *reinterpret_cast<Vector<String>*>(&request.responseContentDispositionEncodingFallbackArray);
}

template<typename Request = ResourceRequestBase>
static Request MakeRequest() {
    Request request{};
    request.priority = 1;
    request.allowCookies = true;
    request.isAppInitiated = true;
    request.resourceRequestUpdated = true;
    request.platformRequestUpdated = true;
    request.resourceRequestBodyUpdated = true;
    return request;
}

static LegacyResourceRequestBase MakeLegacyRequest() {
    return MakeRequest<LegacyResourceRequestBase>();
}

static void Clear(auto& request) {
    auto& map = Headers(request);
    while (map.common.size) _ZN7WebCore13HTTPHeaderMap6removeENS_14HTTPHeaderNameE(&map, map.common.buffer[0].key);
    while (map.uncommon.size) {
        String key(map.uncommon.buffer[0].key);
        _ZN7WebCore13HTTPHeaderMap6removeERKN3WTF6StringE(&map, key);
    }
    _ZN3WTF8fastFreeEPv(map.common.buffer);
    _ZN3WTF8fastFreeEPv(map.uncommon.buffer);
    map = HTTPHeaderMap{};
}

static unsigned char ByteAt(const LegacyResourceRequestBase& request, std::size_t offset) {
    unsigned char value = 0;
    std::memcpy(&value, reinterpret_cast<const unsigned char*>(&request) + offset, 1);
    return value;
}

static const void* PointerAt(const LegacyResourceRequestBase& request, std::size_t offset) {
    const void* value = nullptr;
    std::memcpy(&value, reinterpret_cast<const unsigned char*>(&request) + offset, sizeof(value));
    return value;
}

static FormData* CreateForm(const void* data, std::size_t size) {
    auto ref = _ZN7WebCore8FormData6createEPKvm(data, size);
    return std::exchange(ref.m_ptr, nullptr);
}

static FormData* CreateEmptyForm() {
    auto ref = _ZN7WebCore8FormData6createEv();
    return std::exchange(ref.m_ptr, nullptr);
}

static void FreeForm(FormData* form) {
    _ZN7WebCore8FormDataD1Ev(form);
    _ZN3WTF8fastFreeEPv(form);
}

static std::string BodyBytes(const FormDataElement& element) {
    return std::string(reinterpret_cast<const char*>(element.storage.bytes.buffer), element.storage.bytes.size);
}

static FormDataElement& Push(FormData* form) {
    auto& elements = form->elements;
    if (elements.size == elements.capacity) {
        const unsigned capacity = elements.capacity ? elements.capacity * 2 : 4;
        auto* buffer = static_cast<FormDataElement*>(_ZN3WTF10fastMallocEm(capacity * sizeof(FormDataElement)));
        if (elements.size) std::memcpy(buffer, elements.buffer, elements.size * sizeof(FormDataElement));
        _ZN3WTF8fastFreeEPv(elements.buffer);
        elements.buffer = buffer;
        elements.capacity = capacity;
    }
    return elements.buffer[elements.size++];
}

static void PushFile(FormData* form, const String& filename, std::int64_t start, std::int64_t length, bool hasTime = false, double time = 0) {
    auto& element = Push(form);
    std::memset(&element, 0, sizeof(element));
    element.storage.file.filename = filename.impl;
    filename.impl->refCount += 2;
    element.storage.file.fileStart = start;
    element.storage.file.fileLength = length;
    SetModificationTime(element, hasTime, time);
    element.index = 1;
}

static void PushValueless(FormData* form) {
    auto& element = Push(form);
    std::memset(&element, 0, sizeof(element));
    element.index = 0xFFFFFFFF;
}

static void ReleaseRequest(auto& request) {
    NKWebKit::WtfAbi::Release(request.url.impl);
    NKWebKit::WtfAbi::Release(request.firstPartyForCookies.impl);
    Clear(request);
    auto& vector = FallbackArray(request);
    for (unsigned i = 0; i < vector.size; ++i) NKWebKit::WtfAbi::Release(vector.buffer[i].impl);
    if (vector.buffer) _ZN3WTF8fastFreeEPv(vector.buffer);
    vector.buffer = nullptr;
    vector.capacity = 0;
    vector.size = 0;
    auto* body = static_cast<FormData*>(request.httpBody);
    request.httpBody = nullptr;
    if (body) body->deref();
}

static void SetURLField(NKWebKit::WtfAbi::URL& field, StringImpl& impl, unsigned bits, unsigned pathEnd) {
    impl.refCount += 2;
    field.impl = &impl;
    field.bits = bits;
    field.userStart = 8;
    field.userEnd = 8;
    field.passwordEnd = 8;
    field.hostEnd = 24;
    field.pathAfterLastSlash = 25;
    field.pathEnd = pathEnd;
    field.queryEnd = pathEnd;
}

static void TestLegacyLayout() {
    LegacyResourceRequestBase request{};
    Require(sizeof(request) == 184);
    request.allowCookies = true;
    Require(ByteAt(request, 180) == 0x01);
    request.resourceRequestUpdated = true;
    Require(ByteAt(request, 180) == 0x03);
    request.platformRequestUpdated = true;
    Require(ByteAt(request, 180) == 0x07);
    request.resourceRequestBodyUpdated = true;
    Require(ByteAt(request, 180) == 0x0F);
    request.platformRequestBodyUpdated = true;
    Require(ByteAt(request, 180) == 0x1F);
    request.hiddenFromInspector = true;
    Require(ByteAt(request, 180) == 0x3F);
    request.isTopSite = true;
    Require(ByteAt(request, 180) == 0x7F);
    request.isAppInitiated = true;
    Require(ByteAt(request, 180) == 0xFF);
    SetNodeIdentifier(request, 0x11223344);
    const unsigned value = IsWebKit610() ? 176 : 172;
    Require(ByteAt(request, IsWebKit610() ? 172 : 176) == 1 && ByteAt(request, value) == 0x44 && ByteAt(request, value + 3) == 0x11);
}

static void TestSetHTTPBody() {
    auto request = MakeRequest<LegacyResourceRequestBase>();
    request.cachePolicy = 0xA1;
    request.sameSiteDisposition = 0xA2;
    request.priority = 0xA3;
    request.requester = 0xA4;
    SetNodeIdentifier(request, 0x11223344);
    request.platformRequestBodyUpdated = true;
    request.isAppInitiated = false;
    Require(ByteAt(request, 180) == 0x1F);
    auto witness = Make("witness");
    String witnessText(&witness);
    witness.refCount += 2;
    auto* firstForm = CreateForm("abc", 3);
    auto* secondForm = CreateForm("def", 3);
    Require(firstForm->refCount == 1 && secondForm->refCount == 1);
    Require(guestAllocations.empty());
    Require(_ZN3WTF14fastMallocSizeEPKv(firstForm) == (IsWebKit610() ? 80 : 72));
    PushFile(firstForm, witnessText, 0, 1);
    Require(witness.refCount == 6);

    auto* body = firstForm;
    _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(&request, &body);
    Require(request.httpBody == firstForm);
    Require(body == nullptr);
    Require(firstForm->refCount == 1);
    Require(!request.platformRequestBodyUpdated);
    Require(request.resourceRequestBodyUpdated);
    Require(request.platformRequestUpdated);
    Require(PointerAt(request, 160) == firstForm);
    Require(ByteAt(request, 180) == 0x0F);
    Require(request.cachePolicy == 0xA1 && request.sameSiteDisposition == 0xA2 && request.priority == 0xA3 && request.requester == 0xA4);
    Require(NodeIdentifier(request) == 0x11223344);
    Require(request.initiatorIdentifier.impl == nullptr && request.cachePartition.impl == nullptr);

    request.resourceRequestBodyUpdated = false;
    body = secondForm;
    _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(&request, &body);
    Require(request.httpBody == secondForm);
    Require(secondForm->refCount == 1);
    Require(body == nullptr);
    Require(witness.refCount == 4);

    secondForm->ref();
    body = secondForm;
    _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(&request, &body);
    Require(request.httpBody == secondForm);
    Require(secondForm->refCount == 1);
    Require(body == nullptr);
    Require(ByteAt(request, 180) == 0x0F);

    request.resourceRequestUpdated = false;
    secondForm->ref();
    body = secondForm;
    _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(&request, &body);
    Require(request.resourceRequestUpdated);
    Require(request.httpBody == secondForm);
    Require(secondForm->refCount == 1);
    Require(body == nullptr);

    secondForm->ref();
    _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(&request, &body);
    Require(request.httpBody == nullptr);
    Require(secondForm->refCount == 1);
    Require(body == nullptr);

    Require(Throws([&] {
        _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(nullptr, &body);
    }));
    Require(Throws([&] {
        _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(&request, nullptr);
    }));

    FreeForm(secondForm);
    Require(guestAllocations.empty());
}

template<typename Request>
static void TestClearPurposeAndReferrer() {
    auto request = MakeRequest<Request>();
    auto purpose = Make("high");
    auto referrer = Make("https://x.test/");
    String purposeText(&purpose);
    String referrerText(&referrer);
    purpose.refCount += 2;
    referrer.refCount += 2;
    _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&request, HTTPHeaderName::Purpose, &purposeText);
    _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&request, HTTPHeaderName::Referer, &referrerText);
    request.platformRequestUpdated = true;

    _ZN7WebCore19ResourceRequestBase12clearPurposeEv(&request);
    Require(!request.platformRequestUpdated);
    Require(!_ZNK7WebCore19ResourceRequestBase18hasHTTPHeaderFieldENS_14HTTPHeaderNameE(&request, HTTPHeaderName::Purpose));
    Require(purpose.refCount == 4);

    request.platformRequestUpdated = true;
    _ZN7WebCore19ResourceRequestBase12clearPurposeEv(&request);
    Require(!request.platformRequestUpdated);

    _ZN7WebCore19ResourceRequestBase17clearHTTPReferrerEv(&request);
    Require(!_ZNK7WebCore19ResourceRequestBase18hasHTTPHeaderFieldENS_14HTTPHeaderNameE(&request, HTTPHeaderName::Referer));
    Require(referrer.refCount == 4);
    request.platformRequestUpdated = true;
    _ZN7WebCore19ResourceRequestBase17clearHTTPReferrerEv(&request);
    Require(!request.platformRequestUpdated);

    _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&request, HTTPHeaderName::Purpose, &purposeText);
    request.platformRequestUpdated = true;
    request.resourceRequestUpdated = false;
    Require(_ZNK7WebCore19ResourceRequestBase18hasHTTPHeaderFieldENS_14HTTPHeaderNameE(&request, HTTPHeaderName::Purpose));
    Require(purpose.refCount == 6 && !request.resourceRequestUpdated);
    _ZN7WebCore19ResourceRequestBase12clearPurposeEv(&request);
    Require(!_ZNK7WebCore19ResourceRequestBase18hasHTTPHeaderFieldENS_14HTTPHeaderNameE(&request, HTTPHeaderName::Purpose));
    Require(purpose.refCount == 4 && request.resourceRequestUpdated && !request.platformRequestUpdated);
    request.resourceRequestUpdated = false;
    _ZN7WebCore19ResourceRequestBase17clearHTTPReferrerEv(&request);
    Require(request.resourceRequestUpdated);
    Require(Throws([&] { _ZN7WebCore19ResourceRequestBase12clearPurposeEv(nullptr); }));
    Require(Throws([&] { _ZN7WebCore19ResourceRequestBase17clearHTTPReferrerEv(nullptr); }));

    Clear(request);
    Require(purpose.refCount == 4 && referrer.refCount == 4);
}

static std::optional<std::string> PartitionOf(const char* text) {
    StringImpl impl{3, static_cast<unsigned>(std::strlen(text)), text, 4};
    const String domain(&impl);
    std::optional<std::string> partition;
    {
        const String name = _ZN7WebCore19ResourceRequestBase13partitionNameERKN3WTF6StringE(&domain);
        Require(name.impl != nullptr);
        Require(name.impl->length != 0 || name.impl == EmptyStringImpl());
        const auto view = NKWebKit::WtfAbi::ViewOf(name.impl);
        partition.emplace();
        for (unsigned i = 0; i < view.length; ++i) partition->push_back(static_cast<char>(NKWebKit::WtfAbi::CodeUnitAt(view, i)));
    }
    Require(impl.refCount == 3 && impl.data == text);
    return partition;
}

static void TestPartitionName() {
    StringImpl* shared = EmptyStringImpl();
    String null;
    {
        String result = _ZN7WebCore19ResourceRequestBase13partitionNameERKN3WTF6StringE(&null);
        Require(result.impl == shared);
        Require(result.impl->length == 0);
    }

    Require(PartitionOf("example.com") == "example.com");
    Require(PartitionOf("www.example.com") == "example.com");
    Require(PartitionOf("a.b.example.co.uk") == "example.co.uk");
    Require(PartitionOf("WWW.Example.CO.UK") == "example.co.uk");
    Require(PartitionOf("a.user.github.io") == "user.github.io");
    Require(PartitionOf("..www.example.com") == "example.com");
    Require(PartitionOf("localhost") == "localhost");
    Require(PartitionOf("192.168.0.1") == "192.168.0.1");
    for (const char* none : {"", "com", "co.uk", "github.io", "..."}) Require(PartitionOf(none) == "");
    Require(Throws([] { _ZN7WebCore19ResourceRequestBase13partitionNameERKN3WTF6StringE(nullptr); }));
}

template<typename Request>
static void TestSetCachePartition() {
    StringImpl* shared = EmptyStringImpl();
    auto request = MakeRequest<Request>();
    auto partition = Make("example.com");
    String partitionText(&partition);
    partition.refCount += 2;
    _ZN7WebCore19ResourceRequestBase17setCachePartitionERKN3WTF6StringE(&request, &partitionText);
    Require(request.cachePartition.impl == nullptr);
    Require(partition.refCount == 4);
    Require(request.platformRequestUpdated);
    String nullPartition;
    _ZN7WebCore19ResourceRequestBase17setCachePartitionERKN3WTF6StringE(&request, &nullPartition);
    Require(request.platformRequestUpdated);
    _ZN7WebCore19ResourceRequestBase17setCachePartitionERKN3WTF6StringE(nullptr, &partitionText);
    Require(request.platformRequestUpdated);
    (void)shared;
}

template<typename Request>
static void TestSetHTTPHeaderFields() {
    auto request = MakeRequest<Request>();
    auto name = Make("content-TYPE");
    auto custom = Make("X-Custom");
    auto value = Make("v");
    auto junk = Make("j");
    String nameText(&name);
    String customText(&custom);
    String valueText(&value);
    String junkText(&junk);
    name.refCount += 2;
    custom.refCount += 2;
    value.refCount += 2;
    junk.refCount += 2;

    HTTPHeaderMap source{};
    HTTPHeaderMap empty{};
    _ZN7WebCore13HTTPHeaderMap3setERKN3WTF6StringES4_(&source, nameText, valueText);
    _ZN7WebCore13HTTPHeaderMap3setERKN3WTF6StringES4_(&source, customText, valueText);
    _ZN7WebCore13HTTPHeaderMap3setERKN3WTF6StringES4_(&Headers(request), nameText, junkText);
    request.platformRequestUpdated = true;

    _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(&request, reinterpret_cast<NKWebKit::WebCoreAbi::HTTPHeaderMap*>(&source));
    Require(!request.platformRequestUpdated);
    Require(source.common.buffer == nullptr && source.common.size == 0 && source.common.capacity == 0);
    Require(source.uncommon.buffer == nullptr && source.uncommon.size == 0 && source.uncommon.capacity == 0);
    Require(Headers(request).common.size == 1 && Headers(request).uncommon.size == 1);
    Require(Headers(request).common.buffer[0].value.impl == &value);
    Require(Headers(request).uncommon.buffer[0].value.impl == &value);
    Require(junk.refCount == 4);

    request.platformRequestUpdated = true;
    _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(&request, reinterpret_cast<NKWebKit::WebCoreAbi::HTTPHeaderMap*>(&empty));
    Require(!request.platformRequestUpdated);
    Require(Headers(request).common.buffer == nullptr && Headers(request).common.size == 0);
    Require(Headers(request).uncommon.buffer == nullptr && Headers(request).uncommon.size == 0);
    Require(value.refCount == 4);

    HTTPHeaderMap broken{};
    broken.common.size = 2;
    broken.common.capacity = 1;
    request.platformRequestUpdated = true;
    Require(Throws([&] {
        _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(&request, reinterpret_cast<NKWebKit::WebCoreAbi::HTTPHeaderMap*>(&broken));
    }));
    Require(request.platformRequestUpdated);

    request.resourceRequestUpdated = false;
    _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(&request, reinterpret_cast<NKWebKit::WebCoreAbi::HTTPHeaderMap*>(&source));
    Require(request.resourceRequestUpdated && !request.platformRequestUpdated);
    Require(Throws([&] {
        _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(nullptr, reinterpret_cast<NKWebKit::WebCoreAbi::HTTPHeaderMap*>(&source));
    }));
    Require(Throws([&] { _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(&request, nullptr); }));
}

template<typename Request>
static void TestFallbackArray() {
    auto request = MakeRequest<Request>();
    auto one = Make("utf-8");
    auto two = Make("utf-16");
    auto three = Make("latin-1");
    String oneText(&one);
    String twoText(&two);
    String threeText(&three);
    one.refCount += 2;
    two.refCount += 2;
    three.refCount += 2;
    String null;

    _ZN7WebCore19ResourceRequestBase50setResponseContentDispositionEncodingFallbackArrayERKN3WTF6StringES4_S4_(&request, &oneText, &twoText, &threeText);
    Require(!request.platformRequestUpdated);
    auto& vector = FallbackArray(request);
    Require(vector.size == 3 && vector.capacity == 3 && vector.buffer);
    Require(vector.buffer[0].impl == &one && vector.buffer[1].impl == &two && vector.buffer[2].impl == &three);
    Require(one.refCount == 6 && two.refCount == 6 && three.refCount == 6);

    request.platformRequestUpdated = true;
    _ZN7WebCore19ResourceRequestBase50setResponseContentDispositionEncodingFallbackArrayERKN3WTF6StringES4_S4_(&request, &oneText, &null, &threeText);
    Require(vector.size == 2 && vector.capacity == 2);
    Require(vector.buffer[0].impl == &one && vector.buffer[1].impl == &three);
    Require(two.refCount == 4);

    request.platformRequestUpdated = true;
    _ZN7WebCore19ResourceRequestBase50setResponseContentDispositionEncodingFallbackArrayERKN3WTF6StringES4_S4_(&request, &null, &null, &null);
    Require(vector.buffer == nullptr && vector.size == 0 && vector.capacity == 0);
    Require(one.refCount == 4 && three.refCount == 4);

    request.resourceRequestUpdated = false;
    _ZN7WebCore19ResourceRequestBase50setResponseContentDispositionEncodingFallbackArrayERKN3WTF6StringES4_S4_(&request, &oneText, &null, &null);
    Require(request.resourceRequestUpdated && vector.size == 1 && vector.buffer[0].impl == &one);
    _ZN7WebCore19ResourceRequestBase50setResponseContentDispositionEncodingFallbackArrayERKN3WTF6StringES4_S4_(&request, &null, &null, &null);
    Require(vector.size == 0 && one.refCount == 4);
    Require(Throws([&] {
        _ZN7WebCore19ResourceRequestBase50setResponseContentDispositionEncodingFallbackArrayERKN3WTF6StringES4_S4_(nullptr, &oneText, &null, &null);
    }));
}

template<typename Request>
static void TestEqual() {
    auto left = MakeRequest<Request>();
    auto right = MakeRequest<Request>();
    Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));

    auto urlLeft = Make("https://a.test/path");
    auto urlRight = Make("https://a.test/path");
    auto partyLeft = Make("https://x.test/");
    auto partyRight = Make("https://x.test/");
    String urlLeftText(&urlLeft);
    String urlRightText(&urlRight);
    String partyLeftText(&partyLeft);
    String partyRightText(&partyRight);
    urlLeft.refCount += 2;
    urlRight.refCount += 2;
    partyLeft.refCount += 2;
    partyRight.refCount += 2;
    SetURLField(left.url, urlLeft, 3, 17);
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    SetURLField(right.url, urlRight, 3, 17);
    Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));

    right.cachePolicy = 1;
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    right.cachePolicy = 0;
    right.timeoutInterval = 5;
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    right.timeoutInterval = 0;

    SetURLField(left.firstPartyForCookies, partyLeft, 0, 0);
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    SetURLField(right.firstPartyForCookies, partyRight, 0, 0);
    Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));

    left.sameSiteDisposition = 1;
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    right.sameSiteDisposition = 1;
    left.sameSiteDisposition = 2;
    right.sameSiteDisposition = 0;
    Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    left.sameSiteDisposition = 1;
    right.sameSiteDisposition = 1;
    left.isTopSite = true;
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    right.isTopSite = true;

    auto method = Make("POST");
    String methodText(&method);
    method.refCount += 2;
    _ZN7WebCore19ResourceRequestBase13setHTTPMethodERKN3WTF6StringE(&left, &methodText);
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    _ZN7WebCore19ResourceRequestBase13setHTTPMethodERKN3WTF6StringE(&right, &methodText);
    Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));

    left.allowCookies = false;
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    right.allowCookies = false;
    left.priority = 3;
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    right.priority = 3;
    left.requester = 2;
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    right.requester = 2;
    Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));

    auto type = Make("text/html");
    String typeText(&type);
    type.refCount += 2;
    _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&left, HTTPHeaderName::ContentType, &typeText);
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&right, HTTPHeaderName::ContentType, &typeText);
    Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));

    auto plain = Make("text/plain");
    String plainText(&plain);
    plain.refCount += 2;
    _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&right, HTTPHeaderName::ContentType, &plainText);
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&right, HTTPHeaderName::ContentType, &typeText);
    Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));

    auto custom = Make("X-Custom");
    auto leftValue = Make("l");
    auto rightValue = Make("r");
    String customText(&custom);
    String leftValueText(&leftValue);
    String rightValueText(&rightValue);
    custom.refCount += 2;
    leftValue.refCount += 2;
    rightValue.refCount += 2;
    _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldERKN3WTF6StringES4_(&left, &customText, &leftValueText);
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldERKN3WTF6StringES4_(&right, &customText, &rightValueText);
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldERKN3WTF6StringES4_(&right, &customText, &leftValueText);
    Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));

    auto witness = Make("witness");
    String witnessText(&witness);
    witness.refCount += 2;
    auto* bodyLeft = CreateForm("ab", 2);
    auto* bodyRight = CreateForm("ab", 2);
    left.httpBody = bodyLeft;
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    right.httpBody = bodyRight;
    Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    _ZN7WebCore8FormData10appendDataEPKvm(bodyRight, "c", 1);
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    right.httpBody = bodyLeft;
    PushFile(bodyRight, witnessText, 0, 1);
    Require(witness.refCount == 6);
    bodyRight->deref();
    Require(witness.refCount == 4);
    Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    right.httpBody = nullptr;
    Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
    left.httpBody = nullptr;
    PushFile(bodyLeft, witnessText, 0, 1);
    Require(witness.refCount == 6);
    bodyLeft->deref();
    Require(witness.refCount == 4);

    {
        auto file = Make("file.bin");
        String fileText(&file);
        file.refCount += 2;
        auto* fileLeft = CreateEmptyForm();
        auto* fileRight = CreateEmptyForm();
        PushFile(fileLeft, fileText, 0, 5, true, 3);
        PushFile(fileRight, fileText, 0, 5, false, 3);
        left.httpBody = fileLeft;
        right.httpBody = fileRight;
        Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
        left.httpBody = nullptr;
        right.httpBody = nullptr;
        FreeForm(fileLeft);
        FreeForm(fileRight);

        auto* disengagedLeft = CreateEmptyForm();
        auto* disengagedRight = CreateEmptyForm();
        PushFile(disengagedLeft, fileText, 0, 5, false, 3);
        PushFile(disengagedRight, fileText, 0, 5, false, 7);
        left.httpBody = disengagedLeft;
        right.httpBody = disengagedRight;
        Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
        left.httpBody = nullptr;
        right.httpBody = nullptr;
        FreeForm(disengagedLeft);
        FreeForm(disengagedRight);

        auto* engagedLeft = CreateEmptyForm();
        auto* engagedRight = CreateEmptyForm();
        PushFile(engagedLeft, fileText, 0, 5, true, 3);
        PushFile(engagedRight, fileText, 0, 5, true, 4);
        left.httpBody = engagedLeft;
        right.httpBody = engagedRight;
        Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
        left.httpBody = nullptr;
        right.httpBody = nullptr;
        FreeForm(engagedLeft);
        FreeForm(engagedRight);
        Require(file.refCount == 4);
        Require(guestAllocations.empty());
    }

    {
        auto* valuelessLeft = CreateEmptyForm();
        auto* valuelessRight = CreateEmptyForm();
        PushValueless(valuelessLeft);
        PushValueless(valuelessRight);
        left.httpBody = valuelessLeft;
        right.httpBody = valuelessRight;
        Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
        Require(!_ZNK7WebCore19ResourceRequestBase9hasUploadEv(&left));
        left.httpBody = nullptr;
        right.httpBody = nullptr;
        FreeForm(valuelessLeft);
        FreeForm(valuelessRight);
        Require(guestAllocations.empty());
    }

    for (auto* request : {&left, &right}) {
        request->resourceRequestUpdated = false;
        request->resourceRequestBodyUpdated = false;
        request->timeoutInterval += 1;
        Require(!_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
        Require(request->resourceRequestUpdated && !request->resourceRequestBodyUpdated);
        request->timeoutInterval -= 1;
        Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&left, &right));
        Require(request->resourceRequestBodyUpdated);
    }
    Require(Throws([&] { _ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(nullptr, &right); }));

    ReleaseRequest(left);
    ReleaseRequest(right);
    Require(guestAllocations.empty());
}

static void TestHTTPHeaderFieldString() {
    auto request = MakeRequest<LegacyResourceRequestBase>();
    auto& map = Headers(request);
    auto known = Make("content-TYPE");
    auto custom = Make("X-Custom");
    auto value = Make("v");
    String knownText(&known);
    String customText(&custom);
    String valueText(&value);
    known.refCount += 2;
    custom.refCount += 2;
    value.refCount += 2;

    _ZN7WebCore13HTTPHeaderMap3setERKN3WTF6StringES4_(&map, customText, valueText);
    Require(map.common.size == 0 && map.uncommon.size == 1);
    {
        String other = _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldERKN3WTF6StringE(&request, &customText);
        Require(other.impl == &value && value.refCount == 8);
    }
    _ZN7WebCore13HTTPHeaderMap3setERKN3WTF6StringES4_(&map, knownText, valueText);
    Require(map.common.size == 1 && map.uncommon.size == 1);
    Require(PointerAt(request, 112) == map.common.buffer && PointerAt(request, 128) == map.uncommon.buffer);

    {
        String got = _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldERKN3WTF6StringE(&request, &knownText);
        Require(got.impl == &value && value.refCount == 10);
        String other = _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldERKN3WTF6StringE(&request, &customText);
        Require(other.impl == &value && value.refCount == 12);
        String again = _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldERKN3WTF6StringE(&request, &knownText);
        Require(again.impl == &value && value.refCount == 14);
    }
    Require(value.refCount == 8);

    auto absent = Make("X-Absent");
    String absentText(&absent);
    absent.refCount += 2;
    String absentValue = _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldERKN3WTF6StringE(&request, &absentText);
    Require(absentValue.impl == nullptr);

    request.resourceRequestUpdated = false;
    Require(Text(_ZNK7WebCore19ResourceRequestBase15httpHeaderFieldERKN3WTF6StringE(&request, &knownText)) == "v" && request.resourceRequestUpdated);
    Require(Throws([&] { String got = _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldERKN3WTF6StringE(nullptr, &knownText); }));
    Require(Throws([&] { String got = _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldERKN3WTF6StringE(&request, nullptr); }));

    Clear(request);
    Require(known.refCount == 4 && custom.refCount == 4 && value.refCount == 4);
}

template<typename Request>
static void TestHTTPHeaderFieldsGetter() {
    auto request = MakeRequest<Request>();
    auto& fields = _ZNK7WebCore19ResourceRequestBase16httpHeaderFieldsEv(&request);
    Require(static_cast<const void*>(&fields) == static_cast<const void*>(&request.httpHeaderFields));
    request.resourceRequestUpdated = false;
    Require(&_ZNK7WebCore19ResourceRequestBase16httpHeaderFieldsEv(&request) == &fields && request.resourceRequestUpdated);
    Require(Throws([&] { auto& other = _ZNK7WebCore19ResourceRequestBase16httpHeaderFieldsEv(nullptr); }));
}

template<typename Request>
static void TestHTTPBodyHasUpload() {
    auto request = MakeRequest<Request>();
    Require(HTTPBody(&request) == nullptr);
    Require(!_ZNK7WebCore19ResourceRequestBase9hasUploadEv(&request));

    auto* form = CreateForm("x", 1);
    request.httpBody = form;
    constexpr bool returnsReference = std::is_same_v<Request, ResourceRequestBase>;
    Require(HTTPBody(&request) == form);
    Require(form->refCount == (returnsReference ? 2 : 1));
    if (returnsReference) form->deref();
    Require(!_ZNK7WebCore19ResourceRequestBase9hasUploadEv(&request));

    URL blobURL{};
    auto blobText = Make("https://blob.test/");
    blobURL.impl = &blobText;
    _ZN7WebCore8FormData10appendBlobERKN3WTF3URLE(form, &blobURL);
    Require(blobText.refCount == 4);
    Require(_ZNK7WebCore19ResourceRequestBase9hasUploadEv(&request));

    auto file = Make("file.bin");
    String fileText(&file);
    file.refCount += 2;
    PushFile(form, fileText, 0, 5);
    Require(file.refCount == 6);
    Require(_ZNK7WebCore19ResourceRequestBase9hasUploadEv(&request));

    for (const bool isRequestUpdated : {true, false}) {
        request.resourceRequestUpdated = isRequestUpdated;
        request.resourceRequestBodyUpdated = false;
        Require(HTTPBody(&request) == form);
        Require(request.resourceRequestUpdated && request.resourceRequestBodyUpdated);
        if (returnsReference) form->deref();
        request.resourceRequestUpdated = isRequestUpdated;
        request.resourceRequestBodyUpdated = false;
        Require(_ZNK7WebCore19ResourceRequestBase9hasUploadEv(&request));
        Require(request.resourceRequestUpdated && request.resourceRequestBodyUpdated);
    }
    Require(Throws([&] { HTTPBody(static_cast<const Request*>(nullptr)); }));
    Require(Throws([&] { _ZNK7WebCore19ResourceRequestBase9hasUploadEv(nullptr); }));

    request.httpBody = nullptr;
    form->deref();
    Require(file.refCount == 4 && blobText.refCount == 2);
    Require(guestAllocations.empty());
}

template<typename Request>
static void TestRemoveCredentials() {
    auto request = MakeRequest<Request>();
    auto plain = Make("https://a.test/path");
    String plainText(&plain);
    plain.refCount += 2;
    SetURLField(request.url, plain, 3, 19);
    request.platformRequestUpdated = true;
    _ZN7WebCore19ResourceRequestBase17removeCredentialsEv(&request);
    Require(request.platformRequestUpdated);
    Require(request.url.impl == &plain);
    Require(request.url.userStart == 8 && request.url.userEnd == 8 && request.url.passwordEnd == 8);

    auto credentialed = Make("https://user:pass@a.test/path");
    String credentialedText(&credentialed);
    credentialed.refCount += 2;
    NKWebKit::WtfAbi::Release(request.url.impl);
    SetURLField(request.url, credentialed, 3, 29);
    request.url.userEnd = 12;
    request.url.passwordEnd = 17;
    request.platformRequestUpdated = true;
    request.url.bits = 2;
    request.platformRequestUpdated = true;
    _ZN7WebCore19ResourceRequestBase17removeCredentialsEv(&request);
    Require(!request.platformRequestUpdated);
    Require(request.url.impl == &credentialed);
    Require(request.url.userStart == 8 && request.url.userEnd == 12 && request.url.passwordEnd == 17);
    request.url.bits = 3;

    for (const auto& [userStart, passwordEnd, hostEnd] : {std::array<unsigned, 3>{8, 100, 24}, {8, 100, 100}, {30, 31, 24}, {8, 25, 24}}) {
        request.url.userStart = userStart;
        request.url.passwordEnd = passwordEnd;
        request.url.hostEnd = hostEnd;
        request.platformRequestUpdated = true;
        Require(Throws([&] { _ZN7WebCore19ResourceRequestBase17removeCredentialsEv(&request); }));
        Require(request.platformRequestUpdated && request.url.impl == &credentialed && credentialed.refCount == 6);
    }
    request.url.userStart = 8;
    request.url.passwordEnd = 17;
    request.url.hostEnd = 24;

    request.platformRequestUpdated = true;
    _ZN7WebCore19ResourceRequestBase17removeCredentialsEv(&request);
    Require(!request.platformRequestUpdated);
    Require(TextOf(request.url.impl) == "https://a.test/path");
    Require(request.url.userStart == 8 && request.url.userEnd == 8 && request.url.passwordEnd == 8);
    Require(credentialed.refCount == 4);

    request.resourceRequestUpdated = false;
    _ZN7WebCore19ResourceRequestBase17removeCredentialsEv(&request);
    Require(request.resourceRequestUpdated && TextOf(request.url.impl) == "https://a.test/path");
    Require(Throws([&] { _ZN7WebCore19ResourceRequestBase17removeCredentialsEv(nullptr); }));
    ReleaseRequest(request);
    Require(plain.refCount == 4);
    Require(credentialed.refCount == 4);
}

template<typename Request>
static void TestSetExistingHTTPReferrer() {
    auto request = MakeRequest<Request>();
    request.platformRequestUpdated = true;
    _ZN7WebCore19ResourceRequestBase37setExistingHTTPReferrerToOriginStringEv(&request);
    Require(request.platformRequestUpdated);

    const std::pair<const char*, const char*> cases[] = {
        {"https://x.test/page?q#f", "https://x.test/"},
        {"HTTPS://user:pw@X.Test:443/page", "https://x.test/"},
        {"http://x.test:80/", "http://x.test/"},
        {"https://x.test:8443/a/b", "https://x.test:8443/"},
        {"ws://x.test:443/", "ws://x.test:443/"},
        {"file:///tmp/page.html", "file:///"},
        {"about:blank", "<null>"},
        {"data:text/plain,x", "<null>"},
        {"not a url", "<null>"},
        {"", "<null>"},
    };
    for (const auto& [input, expected] : cases) {
        auto source = Make(input);
        String sourceText(&source);
        source.refCount += 2;
        _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&request, HTTPHeaderName::Referer, &sourceText);
        request.platformRequestUpdated = true;
        _ZN7WebCore19ResourceRequestBase37setExistingHTTPReferrerToOriginStringEv(&request);
        Require(!request.platformRequestUpdated);
        Require(_ZNK7WebCore19ResourceRequestBase18hasHTTPHeaderFieldENS_14HTTPHeaderNameE(&request, HTTPHeaderName::Referer));
        Require(Text(_ZNK7WebCore19ResourceRequestBase12httpReferrerEv(&request)) == expected);
        Require(source.refCount == 4);
    }

    auto referrer = Make("https://x.test/page");
    String referrerText(&referrer);
    referrer.refCount += 2;
    auto blob = Make("blob:https://x.test/id");
    String blobText(&blob);
    blob.refCount += 2;
    _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&request, HTTPHeaderName::Referer, &blobText);
    Require(Throws([&] { _ZN7WebCore19ResourceRequestBase37setExistingHTTPReferrerToOriginStringEv(&request); }));
    Require(TextOf(_ZNK7WebCore19ResourceRequestBase12httpReferrerEv(&request).impl) == "blob:https://x.test/id");

    _ZN7WebCore19ResourceRequestBase17clearHTTPReferrerEv(&request);
    request.platformRequestUpdated = true;
    request.resourceRequestUpdated = false;
    _ZN7WebCore19ResourceRequestBase37setExistingHTTPReferrerToOriginStringEv(&request);
    Require(request.platformRequestUpdated && !request.resourceRequestUpdated);
    _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&request, HTTPHeaderName::Referer, &referrerText);
    request.platformRequestUpdated = true;
    request.resourceRequestUpdated = false;
    _ZN7WebCore19ResourceRequestBase37setExistingHTTPReferrerToOriginStringEv(&request);
    Require(TextOf(_ZNK7WebCore19ResourceRequestBase12httpReferrerEv(&request).impl) == "https://x.test/");
    Require(request.resourceRequestUpdated && !request.platformRequestUpdated);
    Require(Throws([&] { _ZN7WebCore19ResourceRequestBase37setExistingHTTPReferrerToOriginStringEv(nullptr); }));

    Clear(request);
    Require(referrer.refCount == 4);
}

template<typename Request>
static void TestIsolatedCopy() {
    {
        auto source = MakeRequest<Request>();
        auto url = Make("https://example.test/path");
        String urlText(&url);
        url.refCount += 2;
        SetURLField(source.url, url, 3, 25);

        auto method = Make("POST");
        String methodText(&method);
        method.refCount += 2;
        _ZN7WebCore19ResourceRequestBase13setHTTPMethodERKN3WTF6StringE(&source, &methodText);

        auto initiator = Make("worker-1");
        String initiatorText(&initiator);
        initiator.refCount += 2;
        source.initiatorIdentifier.impl = &initiator;
        initiator.refCount += 2;

        auto type = Make("text/html");
        String typeText(&type);
        type.refCount += 2;
        _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&source, HTTPHeaderName::ContentType, &typeText);

        auto customName = Make("X-Custom");
        auto customValue = Make("custom");
        String customNameText(&customName);
        String customValueText(&customValue);
        customName.refCount += 2;
        customValue.refCount += 2;
        _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldERKN3WTF6StringES4_(&source, &customNameText, &customValueText);

        auto first = Make("utf-8");
        auto second = Make("utf-16");
        String firstText(&first);
        String secondText(&second);
        first.refCount += 2;
        second.refCount += 2;
        String null;
        _ZN7WebCore19ResourceRequestBase50setResponseContentDispositionEncodingFallbackArrayERKN3WTF6StringES4_S4_(&source, &firstText, &secondText, &null);

        auto partition = Make("example.test");
        String partitionText(&partition);
        partition.refCount += 2;
        source.cachePartition.impl = &partition;
        partition.refCount += 2;

        source.timeoutInterval = 30;
        source.cachePolicy = 2;
        source.priority = 3;
        source.requester = 5;
        source.isTopSite = true;
        source.allowCookies = false;
        source.isAppInitiated = false;
        source.sameSiteDisposition = 1;
        SetNodeIdentifier(source, 0x700);
        if constexpr (requires { source.useAdvancedPrivacyProtections; }) source.useAdvancedPrivacyProtections = true;

        auto copy = IsolatedCopy(&source);
        Require(copy.timeoutInterval == 30 && copy.cachePolicy == 2 && copy.priority == 3 && copy.requester == 5);
        Require(copy.isTopSite && !copy.allowCookies && !copy.isAppInitiated);
        Require(copy.sameSiteDisposition == 1);
        Require(NodeIdentifier(copy) == 0x700);
        if constexpr (requires { copy.useAdvancedPrivacyProtections; }) Require(copy.useAdvancedPrivacyProtections && !copy.privacyProxyFailClosedForUnreachableNonMainHosts);
        Require(copy.url.impl != &url);
        Require(TextOf(copy.url.impl) == "https://example.test/path");
        Require(copy.url.bits == 3 && copy.url.userStart == 8 && copy.url.userEnd == 8 && copy.url.passwordEnd == 8);
        Require(copy.url.hostEnd == 24 && copy.url.pathAfterLastSlash == 25 && copy.url.pathEnd == 25 && copy.url.queryEnd == 25);
        Require(copy.httpMethod.impl != &method && TextOf(copy.httpMethod.impl) == "POST");
        Require(copy.initiatorIdentifier.impl != &initiator && TextOf(copy.initiatorIdentifier.impl) == "worker-1");
        Require(copy.cachePartition.impl && copy.cachePartition.impl->length == 0);
        Require(copy.firstPartyForCookies.impl == nullptr && copy.httpBody == nullptr);
        auto& copyHeaders = *reinterpret_cast<HTTPHeaderMap*>(&copy.httpHeaderFields);
        Require(copyHeaders.common.size == 1 && copyHeaders.uncommon.size == 1);
        Require(copyHeaders.common.buffer[0].key == HTTPHeaderName::ContentType);
        Require(copyHeaders.common.buffer[0].value.impl != &type && TextOf(copyHeaders.common.buffer[0].value.impl) == "text/html");
        Require(copyHeaders.uncommon.buffer[0].key.impl != &customName && TextOf(copyHeaders.uncommon.buffer[0].key.impl) == "X-Custom");
        Require(copyHeaders.uncommon.buffer[0].value.impl != &customValue && TextOf(copyHeaders.uncommon.buffer[0].value.impl) == "custom");
        auto& copyArray = *reinterpret_cast<Vector<String>*>(&copy.responseContentDispositionEncodingFallbackArray);
        Require(copyArray.size == 2 && copyArray.capacity == 2);
        Require(copyArray.buffer[0].impl != &first && TextOf(copyArray.buffer[0].impl) == "utf-8");
        Require(copyArray.buffer[1].impl != &second && TextOf(copyArray.buffer[1].impl) == "utf-16");
        Require(copy.resourceRequestUpdated && !copy.platformRequestUpdated && copy.resourceRequestBodyUpdated && !copy.platformRequestBodyUpdated);
        Require(!copy.hiddenFromInspector);
        Require(source.url.impl == &url && source.initiatorIdentifier.impl == &initiator && source.cachePartition.impl == &partition);
        Require(Headers(source).common.size == 1 && Headers(source).uncommon.size == 1);
        Require(FallbackArray(source).size == 2);
        Require(url.refCount == 6 && method.refCount == 6 && initiator.refCount == 6 && partition.refCount == 6);
        ReleaseRequest(copy);
        ReleaseRequest(source);
    }

    {
        auto source = MakeRequest<Request>();
        source.httpBody = CreateForm("xy", 2);
        auto copy = IsolatedCopy(&source);
        auto* isolatedForm = static_cast<FormData*>(copy.httpBody);
        Require(isolatedForm && isolatedForm != source.httpBody);
        Require(isolatedForm->refCount == 1);
        Require(isolatedForm->elements.size == 1);
        Require(BodyBytes(isolatedForm->elements.buffer[0]) == "xy");
        Require(static_cast<FormData*>(source.httpBody)->refCount == 1);
        Require(!copy.platformRequestBodyUpdated && copy.resourceRequestBodyUpdated);
        ReleaseRequest(copy);
        ReleaseRequest(source);
        Require(guestAllocations.empty());
    }

    auto minimal = MakeRequest<Request>();
    auto get = Make("GET");
    String getText(&get);
    get.refCount += 2;
    _ZN7WebCore19ResourceRequestBase13setHTTPMethodERKN3WTF6StringE(&minimal, &getText);
    auto minimalCopy = IsolatedCopy(&minimal);
    Require(minimalCopy.httpMethod.impl != &get);
    Require(TextOf(minimalCopy.httpMethod.impl) == "GET");
    Require(minimalCopy.httpMethod.impl->refCount == 2);
    Require(minimalCopy.httpMethod.impl->hashAndFlags == 4);
    Require(minimalCopy.timeoutInterval == 0 && minimalCopy.cachePolicy == 0 && minimalCopy.priority == 1 && minimalCopy.requester == 0);
    Require(minimalCopy.allowCookies && minimalCopy.isAppInitiated == !IsWebKit610() && !minimalCopy.isTopSite);
    Require(minimalCopy.sameSiteDisposition == 0);
    Require(minimalCopy.initiatorIdentifier.impl == nullptr && minimalCopy.httpBody == nullptr);
    Require(!NodeIdentifier(minimalCopy));
    Require(!minimalCopy.hiddenFromInspector);
    Require(minimalCopy.cachePartition.impl && minimalCopy.cachePartition.impl->length == 0);
    Require(minimalCopy.url.impl == nullptr && minimalCopy.firstPartyForCookies.impl == nullptr);
    auto& minimalHeaders = *reinterpret_cast<HTTPHeaderMap*>(&minimalCopy.httpHeaderFields);
    Require(minimalHeaders.common.size == 0 && minimalHeaders.uncommon.size == 0);
    auto& minimalArray = *reinterpret_cast<Vector<String>*>(&minimalCopy.responseContentDispositionEncodingFallbackArray);
    Require(minimalArray.size == 0 && minimalArray.buffer == nullptr);
    ReleaseRequest(minimalCopy);
    ReleaseRequest(minimal);

    auto gated = MakeRequest<Request>();
    gated.resourceRequestUpdated = false;
    gated.resourceRequestBodyUpdated = false;
    auto gatedCopy = IsolatedCopy(&gated);
    Require(gated.resourceRequestUpdated && !gated.resourceRequestBodyUpdated);
    Require(gatedCopy.resourceRequestUpdated && gatedCopy.resourceRequestBodyUpdated);
    ReleaseRequest(gatedCopy);
    Require(Throws([&] { IsolatedCopy(static_cast<const Request*>(nullptr)); }));
    Require(Throws([&] { _ZNK7WebCore19ResourceRequestBase12isolatedCopyEv(nullptr, &gated); }));
    Require(guestAllocations.empty());
}

template<typename Request>
static void TestSetAsIsolatedCopy() {
    {
        auto destination = MakeRequest<Request>();
        auto junkUrl = Make("https://old.test/");
        String junkUrlText(&junkUrl);
        junkUrl.refCount += 2;
        SetURLField(destination.url, junkUrl, 3, 16);
        auto junkMethod = Make("DELETE");
        String junkMethodText(&junkMethod);
        junkMethod.refCount += 2;
        _ZN7WebCore19ResourceRequestBase13setHTTPMethodERKN3WTF6StringE(&destination, &junkMethodText);
        auto junkType = Make("junk/type");
        String junkTypeText(&junkType);
        junkType.refCount += 2;
        _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&destination, HTTPHeaderName::ContentType, &junkTypeText);
        destination.platformRequestUpdated = true;

        auto source = MakeRequest<Request>();
        auto url = Make("https://example.test/path");
        String urlText(&url);
        url.refCount += 2;
        SetURLField(source.url, url, 3, 25);
        auto method = Make("POST");
        String methodText(&method);
        method.refCount += 2;
        _ZN7WebCore19ResourceRequestBase13setHTTPMethodERKN3WTF6StringE(&source, &methodText);
        auto initiator = Make("worker-1");
        String initiatorText(&initiator);
        initiator.refCount += 2;
        source.initiatorIdentifier.impl = &initiator;
        initiator.refCount += 2;
        auto type = Make("text/html");
        String typeText(&type);
        type.refCount += 2;
        _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&source, HTTPHeaderName::ContentType, &typeText);
        auto customName = Make("X-Custom");
        auto customValue = Make("custom");
        String customNameText(&customName);
        String customValueText(&customValue);
        customName.refCount += 2;
        customValue.refCount += 2;
        _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldERKN3WTF6StringES4_(&source, &customNameText, &customValueText);
        auto first = Make("utf-8");
        auto second = Make("utf-16");
        String firstText(&first);
        String secondText(&second);
        first.refCount += 2;
        second.refCount += 2;
        String null;
        _ZN7WebCore19ResourceRequestBase50setResponseContentDispositionEncodingFallbackArrayERKN3WTF6StringES4_S4_(&source, &firstText, &secondText, &null);
        auto partition = Make("example.test");
        String partitionText(&partition);
        partition.refCount += 2;
        source.cachePartition.impl = &partition;
        partition.refCount += 2;
        source.timeoutInterval = 30;
        source.cachePolicy = 2;
        source.priority = 3;
        source.requester = 5;
        source.isTopSite = true;
        source.allowCookies = false;
        source.isAppInitiated = false;
        source.sameSiteDisposition = 1;
        SetNodeIdentifier(source, 0x700);
        if constexpr (requires { source.useAdvancedPrivacyProtections; }) source.useAdvancedPrivacyProtections = true;
        source.httpBody = CreateForm("body", 4);

        _ZN7WebCore19ResourceRequestBase17setAsIsolatedCopyERKNS_15ResourceRequestE(&destination, &source);
        Require(!destination.platformRequestUpdated);
        Require(destination.timeoutInterval == 30 && destination.cachePolicy == 2 && destination.priority == 3 && destination.requester == 5);
        Require(destination.isTopSite && !destination.allowCookies && destination.isAppInitiated == IsWebKit610());
        Require(destination.sameSiteDisposition == 1);
        Require(NodeIdentifier(destination) == 0x700);
        if constexpr (requires { destination.useAdvancedPrivacyProtections; }) Require(destination.useAdvancedPrivacyProtections && !destination.privacyProxyFailClosedForUnreachableNonMainHosts);
        Require(destination.url.impl != &url && TextOf(destination.url.impl) == "https://example.test/path");
        Require(destination.url.bits == 3 && destination.url.pathEnd == 25);
        Require(destination.httpMethod.impl != &method && TextOf(destination.httpMethod.impl) == "POST");
        Require(destination.initiatorIdentifier.impl != &initiator && TextOf(destination.initiatorIdentifier.impl) == "worker-1");
        Require(destination.cachePartition.impl == nullptr);
        auto& destinationHeaders = *reinterpret_cast<HTTPHeaderMap*>(&destination.httpHeaderFields);
        Require(destinationHeaders.common.size == 1 && destinationHeaders.uncommon.size == 1);
        Require(destinationHeaders.common.buffer[0].value.impl != &type && TextOf(destinationHeaders.common.buffer[0].value.impl) == "text/html");
        auto& destinationArray = *reinterpret_cast<Vector<String>*>(&destination.responseContentDispositionEncodingFallbackArray);
        Require(destinationArray.size == 2 && TextOf(destinationArray.buffer[0].impl) == "utf-8" && TextOf(destinationArray.buffer[1].impl) == "utf-16");
        auto* destinationBody = static_cast<FormData*>(destination.httpBody);
        Require(destinationBody && destinationBody != source.httpBody);
        Require(destinationBody->refCount == 1);
        Require(destinationBody->elements.size == 1);
        Require(BodyBytes(destinationBody->elements.buffer[0]) == "body");
        Require(static_cast<FormData*>(source.httpBody)->refCount == 1);
        Require(junkUrl.refCount == 4 && junkMethod.refCount == 4 && junkType.refCount == 4);
        Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&destination, &source));

        Require(Throws([&] { _ZN7WebCore19ResourceRequestBase17setAsIsolatedCopyERKNS_15ResourceRequestE(nullptr, &source); }));
        Require(Throws([&] { _ZN7WebCore19ResourceRequestBase17setAsIsolatedCopyERKNS_15ResourceRequestE(&destination, nullptr); }));
        auto unmarkedDestination = MakeRequest<Request>();
        unmarkedDestination.resourceRequestUpdated = false;
        source.resourceRequestUpdated = false;
        source.resourceRequestBodyUpdated = false;
        _ZN7WebCore19ResourceRequestBase17setAsIsolatedCopyERKNS_15ResourceRequestE(&unmarkedDestination, &source);
        Require(unmarkedDestination.resourceRequestUpdated && source.resourceRequestUpdated && !source.resourceRequestBodyUpdated);
        Require(_ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&unmarkedDestination, &source) && source.resourceRequestBodyUpdated);
        ReleaseRequest(unmarkedDestination);

        auto emptySource = MakeRequest<Request>();
        _ZN7WebCore19ResourceRequestBase17setAsIsolatedCopyERKNS_15ResourceRequestE(&destination, &emptySource);
        auto& keptArray = *reinterpret_cast<Vector<String>*>(&destination.responseContentDispositionEncodingFallbackArray);
        Require(keptArray.size == 2 && keptArray.capacity == 2);
        Require(keptArray.buffer[0].impl != &first && TextOf(keptArray.buffer[0].impl) == "utf-8");
        Require(keptArray.buffer[1].impl != &second && TextOf(keptArray.buffer[1].impl) == "utf-16");
        Require(NodeIdentifier(destination) == 0x700);
        Require(static_cast<FormData*>(destination.httpBody) == destinationBody);
        Require(destinationBody->refCount == 1);

        ReleaseRequest(destination);
        ReleaseRequest(emptySource);
        ReleaseRequest(source);
        Require(guestAllocations.empty());
    }
}

struct GuardedPages {
    std::size_t pageSize = 0;
    unsigned char* base = nullptr;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &previous) != 0);
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0);
        Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 3);
#endif
    }

    unsigned char* ReadOnly() const { return base + pageSize; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

template<class TFunction>
static bool ThrowsNotImplemented(TFunction function) {
    const auto before = NotImplementedCalls_nid_no_patch();
    try {
        function();
    } catch (const std::invalid_argument&) {
        return false;
    } catch (const std::logic_error&) {
        return false;
    } catch (const std::exception&) {
        return NotImplementedCalls_nid_no_patch() == before + 1;
    }
    return false;
}

template<class TFunction>
static bool ThrowsInvalidArgument(TFunction function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (const std::exception&) {
        return false;
    }
    return false;
}

template<class TFunction>
static bool ThrowsLogicError(TFunction function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return false;
    } catch (const std::logic_error&) {
        return true;
    }
    return false;
}

static std::uintptr_t gBodyWriteWatchStart = 0;
static std::uintptr_t gBodyWriteWatchEnd = 0;
static unsigned gBodyWriteWatchHits = 0;

static void CountBodyWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (bytes == 0 || gBodyWriteWatchStart == 0) return;
    if (address < gBodyWriteWatchEnd && address + bytes > gBodyWriteWatchStart) ++gBodyWriteWatchHits;
}

static void TestGuestPointers() {
    GuardedPages pages;
    auto* guardReq = reinterpret_cast<ResourceRequestBase*>(pages.Guard());
    auto* readOnlyReq = reinterpret_cast<ResourceRequestBase*>(pages.ReadOnly());
    auto* guardLegacy = reinterpret_cast<LegacyResourceRequestBase*>(pages.Guard());
    auto* readOnlyLegacy = reinterpret_cast<LegacyResourceRequestBase*>(pages.ReadOnly());
    auto* guardString = reinterpret_cast<const String*>(pages.Guard());
    auto* guardUrl = reinterpret_cast<const URL*>(pages.Guard());
    auto* guardFormPtr = reinterpret_cast<FormData**>(pages.Guard());
    auto* readOnlyFormPtr = reinterpret_cast<FormData**>(pages.ReadOnly());
    auto* guardHeaders = reinterpret_cast<NKWebKit::WebCoreAbi::HTTPHeaderMap*>(pages.Guard());
    auto* readOnlyHeaders = reinterpret_cast<NKWebKit::WebCoreAbi::HTTPHeaderMap*>(pages.ReadOnly());
    auto* guardResponse = reinterpret_cast<const NKWebKit::WebCoreAbi::ResourceResponseBase*>(pages.Guard());

    StringImpl* guardImplPtr = reinterpret_cast<StringImpl*>(pages.Guard());
    const auto* badImplString = reinterpret_cast<const String*>(&guardImplPtr);
    StringImpl badDataImpl{4, 8, pages.Guard(), 4};
    StringImpl* badDataPtr = &badDataImpl;
    const auto* badDataString = reinterpret_cast<const String*>(&badDataPtr);

    auto req = MakeRequest();
    auto legacy = MakeLegacyRequest();
    auto sample = Make("POST");
    String sampleText(&sample);
    sample.refCount += 2;

    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase3urlEv(guardReq); }));
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase6isNullEv(guardReq); }));
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase7isEmptyEv(guardReq); }));
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase15timeoutIntervalEv(guardReq); }));
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase11cachePolicyEv(guardReq); }));
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase8priorityEv(guardReq); }));
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase10isSameSiteEv(guardReq); }));
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase9isTopSiteEv(guardReq); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase14setCachePolicyENS_26ResourceRequestCachePolicyE(readOnlyReq, 2); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase11setPriorityENS_20ResourceLoadPriorityE(readOnlyReq, 2); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase13setIsSameSiteEb(readOnlyReq, true); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase12setIsTopSiteEb(readOnlyReq, true); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase6setURLERKN3WTF3URLE(&req, guardUrl); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase13setHTTPMethodERKN3WTF6StringE(&req, guardString); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase13setHTTPMethodERKN3WTF6StringE(&req, badDataString); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase15setHTTPReferrerERKN3WTF6StringE(&req, badImplString); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase13partitionNameERKN3WTF6StringE(guardString); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase13partitionNameERKN3WTF6StringE(badImplString); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase13partitionNameERKN3WTF6StringE(badDataString); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(&legacy, guardFormPtr); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(&legacy, readOnlyFormPtr); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(readOnlyLegacy, readOnlyFormPtr); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(&req, guardHeaders); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(&req, readOnlyHeaders); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(readOnlyReq, readOnlyHeaders); }));
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldERKN3WTF6StringE(guardLegacy, &sampleText); }));
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldERKN3WTF6StringE(&legacy, badDataString); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase50setResponseContentDispositionEncodingFallbackArrayERKN3WTF6StringES4_S4_(&req, badImplString, &sampleText, &sampleText); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(&req, guardReq); }));
    Require(ThrowsNotImplemented([&] { IsolatedCopy(guardReq); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase17setAsIsolatedCopyERKNS_15ResourceRequestE(&req, guardReq); }));
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(guardLegacy, guardResponse, false); }));
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&legacy, guardResponse, false); }));

    Require(ThrowsInvalidArgument([&] { _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(readOnlyLegacy, nullptr); }));
    Require(ThrowsInvalidArgument([&] { _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(readOnlyReq, nullptr); }));

    URL readOnlyUrl{};
    readOnlyUrl.impl = reinterpret_cast<StringImpl*>(pages.ReadOnly());
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase6setURLERKN3WTF3URLE(&req, &readOnlyUrl); }));

    auto newBodyRef = _ZN7WebCore8FormData6createEPKvm("abc", 3);
    FormData* incomingBody = std::exchange(newBodyRef.m_ptr, nullptr);
    legacy.httpBody = pages.ReadOnly();
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(&legacy, &incomingBody); }));
    Require(incomingBody != nullptr);
    Require(legacy.httpBody == pages.ReadOnly());
    incomingBody->deref();
    legacy.httpBody = nullptr;

    FormData badElementsBody{};
    badElementsBody.refCount = 1;
    badElementsBody.elements.buffer = reinterpret_cast<FormDataElement*>(pages.Guard());
    badElementsBody.elements.capacity = 1;
    badElementsBody.elements.size = 1;
    req.httpBody = &badElementsBody;
    Require(ThrowsNotImplemented([&] { IsolatedCopy(&req); }));
    req.httpBody = nullptr;

    auto previousRef = _ZN7WebCore8FormData6createEPKvm("abc", 3);
    FormData* previousBody = std::exchange(previousRef.m_ptr, nullptr);
    auto& readOnlyFile = Push(previousBody);
    std::memset(&readOnlyFile, 0, sizeof(readOnlyFile));
    readOnlyFile.storage.file.filename = reinterpret_cast<StringImpl*>(pages.ReadOnly());
    readOnlyFile.index = 1;
    auto replacementRef = _ZN7WebCore8FormData6createEPKvm("def", 3);
    FormData* replacementBody = std::exchange(replacementRef.m_ptr, nullptr);
    legacy.httpBody = previousBody;
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(&legacy, &replacementBody); }));
    Require(legacy.httpBody == previousBody && previousBody->refCount == 1 && replacementBody != nullptr);
    --previousBody->elements.size;
    previousBody->deref();
    replacementBody->deref();
    legacy.httpBody = nullptr;

    req.httpBody = reinterpret_cast<void*>(pages.Guard());
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase9hasUploadEv(&req); }));
    req.httpBody = nullptr;

    {
        NKWebKit::WebCoreAbi::ResourceResponseStatusLayout response302{};
        response302.httpStatusCode = 302;
        auto postMethod = Make("POST");
        String postText(&postMethod);
        postMethod.refCount += 2;
        auto okValue = Make("ok");
        String okText(&okValue);
        okValue.refCount += 2;

        LegacyResourceRequestBase redirectSource = MakeLegacyRequest();
        redirectSource.httpMethod = postText;

        auto& sourceHeaders = Headers(redirectSource);
        NKWebKit::HttpAbi::CommonHeader oneCommon{HTTPHeaderName::Accept, okText};
        sourceHeaders.common = {&oneCommon, 0xFFFFFFFFu, 1};
        Require(ThrowsNotImplemented([&] {
            _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&redirectSource, &response302.head, false);
        }));
        sourceHeaders.common = {nullptr, 0xFFFFFFFFu, 0};
        Require(ThrowsInvalidArgument([&] {
            _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&redirectSource, &response302.head, false);
        }));
        sourceHeaders.common = {};

        NKWebKit::HttpAbi::UncommonHeader oneUncommon{okText, okText};
        sourceHeaders.uncommon = {&oneUncommon, 0xFFFFFFFFu, 1};
        Require(ThrowsNotImplemented([&] {
            _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&redirectSource, &response302.head, false);
        }));
        sourceHeaders.uncommon = {};

        String oneFallback = okText;
        redirectSource.responseContentDispositionEncodingFallbackArray = {&oneFallback, 0xFFFFFFFFu, 1};
        Require(ThrowsNotImplemented([&] {
            _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&redirectSource, &response302.head, false);
        }));
        redirectSource.responseContentDispositionEncodingFallbackArray = {};

        auto* readOnlyImpl = reinterpret_cast<StringImpl*>(pages.ReadOnly());
        NKWebKit::HttpAbi::CommonHeader badCommon{HTTPHeaderName::Accept, String()};
        badCommon.value.impl = guardImplPtr;
        sourceHeaders.common = {&badCommon, 1, 1};
        Require(ThrowsNotImplemented([&] {
            _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&redirectSource, &response302.head, false);
        }));
        badCommon.value.impl = readOnlyImpl;
        Require(ThrowsNotImplemented([&] {
            _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&redirectSource, &response302.head, false);
        }));
        badCommon.value.impl = nullptr;
        sourceHeaders.common = {};

        NKWebKit::HttpAbi::UncommonHeader badUncommon{String(), String()};
        badUncommon.key.impl = guardImplPtr;
        badUncommon.value.impl = okText.impl;
        sourceHeaders.uncommon = {&badUncommon, 1, 1};
        Require(ThrowsNotImplemented([&] {
            _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&redirectSource, &response302.head, false);
        }));
        badUncommon.key.impl = readOnlyImpl;
        Require(ThrowsNotImplemented([&] {
            _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&redirectSource, &response302.head, false);
        }));
        badUncommon.key.impl = okText.impl;
        badUncommon.value.impl = readOnlyImpl;
        Require(ThrowsNotImplemented([&] {
            _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&redirectSource, &response302.head, false);
        }));
        badUncommon.key.impl = nullptr;
        badUncommon.value.impl = nullptr;
        sourceHeaders.uncommon = {};

        String badFallback{};
        badFallback.impl = guardImplPtr;
        redirectSource.responseContentDispositionEncodingFallbackArray = {&badFallback, 1, 1};
        Require(ThrowsNotImplemented([&] {
            _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&redirectSource, &response302.head, false);
        }));
        badFallback.impl = readOnlyImpl;
        Require(ThrowsNotImplemented([&] {
            _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&redirectSource, &response302.head, false);
        }));
        badFallback.impl = nullptr;
        redirectSource.responseContentDispositionEncodingFallbackArray = {};

        redirectSource.httpBody = pages.ReadOnly();
        Require(ThrowsNotImplemented([&] {
            _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&redirectSource, &response302.head, false);
        }));

        auto bodyRef = _ZN7WebCore8FormData6createEPKvm("abc", 3);
        FormData* postBody = std::exchange(bodyRef.m_ptr, nullptr);
        redirectSource.httpBody = postBody;
        gBodyWriteWatchStart = reinterpret_cast<std::uintptr_t>(postBody);
        gBodyWriteWatchEnd = gBodyWriteWatchStart + sizeof(FormData);
        gBodyWriteWatchHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&CountBodyWriteHook);
        LegacyResourceRequestBase redirected =
            _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&redirectSource, &response302.head, false);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        gBodyWriteWatchStart = 0;
        gBodyWriteWatchEnd = 0;
        Require(gBodyWriteWatchHits >= 2);
        Require(redirected.httpBody == nullptr);
        Require(postBody->refCount == 1);
        Clear(redirected);
        redirectSource.httpBody = nullptr;
        postBody->deref();
        Clear(redirectSource);
    }

    {
        auto* readOnlyImpl = reinterpret_cast<StringImpl*>(pages.ReadOnly());
        auto okVal = Make("ok");
        String okStr(&okVal);
        okVal.refCount += 2;
        auto headerReq = MakeRequest();
        auto& existingHeaders = Headers(headerReq);
        NKWebKit::WebCoreAbi::HTTPHeaderMap emptyIncoming{};

        NKWebKit::HttpAbi::CommonHeader badCommon{HTTPHeaderName::Accept, String()};
        badCommon.value.impl = guardImplPtr;
        existingHeaders.common = {&badCommon, 1, 1};
        Require(ThrowsNotImplemented([&] {
            _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(&headerReq, &emptyIncoming);
        }));
        badCommon.value.impl = readOnlyImpl;
        Require(ThrowsNotImplemented([&] {
            _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(&headerReq, &emptyIncoming);
        }));
        auto emptyIsoSource = MakeRequest();
        Require(ThrowsNotImplemented([&] {
            _ZN7WebCore19ResourceRequestBase17setAsIsolatedCopyERKNS_15ResourceRequestE(&headerReq, &emptyIsoSource);
        }));
        badCommon.value.impl = nullptr;
        existingHeaders.common = {};

        NKWebKit::HttpAbi::UncommonHeader badUncommon{String(), String()};
        badUncommon.key.impl = guardImplPtr;
        badUncommon.value.impl = okStr.impl;
        existingHeaders.uncommon = {&badUncommon, 1, 1};
        Require(ThrowsNotImplemented([&] {
            _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(&headerReq, &emptyIncoming);
        }));
        badUncommon.key.impl = readOnlyImpl;
        Require(ThrowsNotImplemented([&] {
            _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(&headerReq, &emptyIncoming);
        }));
        badUncommon.key.impl = okStr.impl;
        badUncommon.value.impl = readOnlyImpl;
        Require(ThrowsNotImplemented([&] {
            _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(&headerReq, &emptyIncoming);
        }));
        badUncommon.key.impl = nullptr;
        badUncommon.value.impl = nullptr;
        existingHeaders.uncommon = {};

        auto trackedCommon = Make("tracked-common");
        String trackedCommonStr(&trackedCommon);
        trackedCommon.refCount += 2;
        _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&headerReq, HTTPHeaderName::Accept, &trackedCommonStr);
        gBodyWriteWatchStart = reinterpret_cast<std::uintptr_t>(&trackedCommon);
        gBodyWriteWatchEnd = gBodyWriteWatchStart + sizeof(StringImpl);
        gBodyWriteWatchHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&CountBodyWriteHook);
        _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(&headerReq, &emptyIncoming);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        gBodyWriteWatchStart = 0;
        gBodyWriteWatchEnd = 0;
        Require(gBodyWriteWatchHits >= 1);
        Require(trackedCommon.refCount == 4);

        String readOnlyStr{};
        readOnlyStr.impl = readOnlyImpl;
        String nullStr{};
        Require(ThrowsNotImplemented([&] {
            _ZN7WebCore19ResourceRequestBase50setResponseContentDispositionEncodingFallbackArrayERKN3WTF6StringES4_S4_(&headerReq, &readOnlyStr, &nullStr, &nullStr);
        }));
        readOnlyStr.impl = nullptr;

        String badExistingFallback{};
        badExistingFallback.impl = readOnlyImpl;
        headerReq.responseContentDispositionEncodingFallbackArray = {&badExistingFallback, 1, 1};
        Require(ThrowsNotImplemented([&] {
            _ZN7WebCore19ResourceRequestBase50setResponseContentDispositionEncodingFallbackArrayERKN3WTF6StringES4_S4_(&headerReq, &nullStr, &nullStr, &nullStr);
        }));
        badExistingFallback.impl = nullptr;
        headerReq.responseContentDispositionEncodingFallbackArray = {};

        ReleaseRequest(headerReq);
        ReleaseRequest(emptyIsoSource);
    }

    ReleaseRequest(req);
    Clear(legacy);
}

static void TestHeaderStorage() {
    GuardedPages pages;
    auto* guardCommon = reinterpret_cast<NKWebKit::HttpAbi::CommonHeader*>(pages.Guard());
    auto* guardUncommon = reinterpret_cast<NKWebKit::HttpAbi::UncommonHeader*>(pages.Guard());
    auto* readOnlyCommon = reinterpret_cast<NKWebKit::HttpAbi::CommonHeader*>(pages.ReadOnly());
    auto* readOnlyUncommon = reinterpret_cast<NKWebKit::HttpAbi::UncommonHeader*>(pages.ReadOnly());
    auto* guardImpl = reinterpret_cast<StringImpl*>(pages.Guard());
    auto* readOnlyImpl = reinterpret_cast<StringImpl*>(pages.ReadOnly());
    auto value = Make("value");
    String valueText(&value);
    value.refCount += 2;
    auto customName = Make("x-custom");
    String customText(&customName);
    customName.refCount += 2;
    auto request = MakeRequest();
    auto legacy = MakeLegacyRequest();
    auto& headers = Headers(request);
    auto& legacyHeaders = Headers(legacy);

    const auto requireCommonReadsFail = [&](NKWebKit::HttpAbi::ProgramHeaderName name) {
        Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldENS_14HTTPHeaderNameE(&request, name); }));
    };
    const auto requireCommonWritesFail = [&](NKWebKit::HttpAbi::ProgramHeaderName name) {
        request.platformRequestUpdated = true;
        Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&request, name, &valueText); }));
        Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase18addHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&request, name, &valueText); }));
        Require(request.platformRequestUpdated && value.refCount == 4);
    };

    headers.common = {guardCommon, 1, 1};
    requireCommonReadsFail(HTTPHeaderName::Referer);
    requireCommonWritesFail(HTTPHeaderName::Referer);
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase18hasHTTPHeaderFieldENS_14HTTPHeaderNameE(&request, HTTPHeaderName::Referer); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase30addHTTPHeaderFieldIfNotPresentENS_14HTTPHeaderNameERKN3WTF6StringE(&request, HTTPHeaderName::Referer, &valueText); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase37setExistingHTTPReferrerToOriginStringEv(&request); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase20clearHTTPContentTypeEv(&request); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase22clearHTTPAuthorizationEv(&request); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase15clearHTTPOriginEv(&request); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase17clearHTTPReferrerEv(&request); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase12clearPurposeEv(&request); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase17makeUnconditionalEv(&request); }));

    const auto readOnlyKey = readOnlyCommon->key;
    headers.common = {readOnlyCommon, 1, 1};
    Require(!_ZNK7WebCore19ResourceRequestBase15httpHeaderFieldENS_14HTTPHeaderNameE(&request, readOnlyKey).impl);
    requireCommonWritesFail(readOnlyKey);
    requireCommonWritesFail(HTTPHeaderName::Referer);
    headers.common = {readOnlyCommon, 2, 1};
    requireCommonWritesFail(HTTPHeaderName::Referer);

    NKWebKit::HttpAbi::CommonHeader entry{HTTPHeaderName::ContentType, String()};
    headers.common = {&entry, 1, 1};
    for (auto* impl : {guardImpl, readOnlyImpl}) {
        entry.value.impl = impl;
        requireCommonReadsFail(HTTPHeaderName::ContentType);
        requireCommonWritesFail(HTTPHeaderName::ContentType);
        Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase20clearHTTPContentTypeEv(&request); }));
        Require(headers.common.size == 1 && entry.value.impl == impl);
        Require(_ZNK7WebCore19ResourceRequestBase18hasHTTPHeaderFieldENS_14HTTPHeaderNameE(&request, HTTPHeaderName::ContentType));
        Require(!_ZNK7WebCore19ResourceRequestBase15httpHeaderFieldENS_14HTTPHeaderNameE(&request, HTTPHeaderName::Referer).impl);
        _ZN7WebCore19ResourceRequestBase17clearHTTPReferrerEv(&request);
    }
    entry.value.impl = nullptr;

    NKWebKit::HttpAbi::CommonHeader conditional[2]{{HTTPHeaderName::IfMatch, valueText}, {HTTPHeaderName::IfRange, String()}};
    conditional[1].value.impl = readOnlyImpl;
    headers.common = {conditional, 2, 2};
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase17makeUnconditionalEv(&request); }));
    Require(headers.common.size == 2 && conditional[0].value.impl == &value && value.refCount == 6);
    conditional[1].value.impl = nullptr;
    headers.common = {};

    const auto requireUncommonFail = [&] {
        Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldERKN3WTF6StringES4_(&request, &customText, &valueText); }));
        Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase18addHTTPHeaderFieldERKN3WTF6StringES4_(&request, &customText, &valueText); }));
    };
    headers.uncommon = {guardUncommon, 1, 1};
    requireUncommonFail();
    headers.uncommon = {readOnlyUncommon, 1, 1};
    requireUncommonFail();
    NKWebKit::HttpAbi::UncommonHeader custom{String(), String()};
    custom.key.impl = guardImpl;
    headers.uncommon = {&custom, 1, 1};
    requireUncommonFail();
    custom.key.impl = &customName;
    custom.value.impl = readOnlyImpl;
    requireUncommonFail();
    headers.uncommon = {};

    legacyHeaders.uncommon = {&custom, 1, 1};
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldERKN3WTF6StringE(&legacy, &customText); }));
    legacyHeaders.uncommon = {guardUncommon, 1, 1};
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldERKN3WTF6StringE(&legacy, &customText); }));
    legacyHeaders.uncommon = {};
    custom.key.impl = nullptr;
    custom.value.impl = nullptr;
}

static void TestReleasedSubstrings() {
    struct Substring {
        StringImpl impl;
        StringImpl* owner;
    };
    static_assert(offsetof(Substring, owner) == 24);
    GuardedPages pages;
    auto legacy = MakeLegacyRequest();
    const auto setBody = [&](FormData** body) {
        _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(&legacy, body);
    };
    for (auto* owner : {pages.Guard(), pages.ReadOnly()}) {
        Substring name{{2, 4, "name", 6}, reinterpret_cast<StringImpl*>(owner)};
        auto* body = CreateEmptyForm();
        for (int index = 0; index < 2; ++index) {
            auto& file = Push(body);
            std::memset(&file, 0, sizeof(file));
            file.storage.file.filename = &name.impl;
            file.index = 1;
        }
        body->elements.size = 1;
        legacy.httpBody = body;
        FormData* replacement = nullptr;
        Require(ThrowsNotImplemented([&] { setBody(&replacement); }));
        Require(legacy.httpBody == body && body->refCount == 1 && name.impl.refCount == 2);
        body->elements.size = 2;
        name.impl.refCount = 4;
        Require(ThrowsNotImplemented([&] { setBody(&replacement); }));
        Require(legacy.httpBody == body && body->refCount == 1 && name.impl.refCount == 4);
        name.impl.refCount = 6;
        setBody(&replacement);
        Require(!legacy.httpBody && name.impl.refCount == 2);
    }
}

static void TestRedirectStatusAndFlag() {
    NKWebKit::WebCoreAbi::ResourceResponseStatusLayout response{};
    response.httpStatusCode = 302;
    std::memset(reinterpret_cast<unsigned char*>(&response) + offsetof(NKWebKit::WebCoreAbi::ResourceResponseStatusLayout, httpStatusCode) + sizeof(short), 0x7f, 2);
    auto method = Make("POST");
    String methodText(&method);
    method.refCount += 2;
    auto source = MakeLegacyRequest();
    source.httpMethod = methodText;
    source.resourceRequestUpdated = false;

    NKWebKit::HttpAbi::CommonHeader entry{HTTPHeaderName::Accept, methodText};
    Headers(source).common = {&entry, 0xFFFFFFFFu, 1};
    Require(ThrowsNotImplemented([&] {
        _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&source, &response.head, false);
    }));
    Require(!source.resourceRequestUpdated);
    Headers(source).common = {};

    auto redirected = _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&source, &response.head, false);
    Require(source.resourceRequestUpdated && redirected.resourceRequestUpdated);
    Require(Text(redirected.httpMethod) == "GET");
    Clear(redirected);
}

template<typename Request, bool isBodyUpdated = true>
alignas(Request) static constexpr std::array<unsigned char, sizeof(Request)> kMarkedRequest = [] {
    std::array<unsigned char, sizeof(Request)> bytes{};
    constexpr unsigned marks = isBodyUpdated ? 0b0101 : 0b0001;
    if constexpr (std::is_same_v<Request, ResourceRequestBase>) bytes[184] = marks;
    else bytes[180] = marks << 1;
    return bytes;
}();

template<typename Request>
static void TestSizeOfRequest() {
    GuardedPages pages;
    const auto hasReferrer = [](const void* request) { return _ZNK7WebCore19ResourceRequestBase18hasHTTPHeaderFieldENS_14HTTPHeaderNameE(request, HTTPHeaderName::Referer); };
    Require(!hasReferrer(pages.Guard() - sizeof(Request)));
    Require(ThrowsNotImplemented([&] { hasReferrer(pages.Guard() - sizeof(Request) + alignof(Request)); }));

    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase13isConditionalEv(pages.Guard()); }));
    Request unmarked{};
    Require(!_ZNK7WebCore19ResourceRequestBase13isConditionalEv(&unmarked) && unmarked.resourceRequestUpdated);
    Require(!_ZNK7WebCore19ResourceRequestBase13isConditionalEv(kMarkedRequest<Request>.data()));
    Require(!HTTPBody(reinterpret_cast<const Request*>(kMarkedRequest<Request>.data())));
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase13isConditionalEv(pages.ReadOnly()); }));
    Require(ThrowsNotImplemented([&] { HTTPBody(reinterpret_cast<const Request*>(kMarkedRequest<Request, false>.data())); }));

    const std::size_t formSize = IsWebKit610() ? 80 : 72;
    unmarked.httpBody = pages.Guard() - formSize;
    Require(!_ZNK7WebCore19ResourceRequestBase9hasUploadEv(&unmarked) && unmarked.resourceRequestBodyUpdated);
    unmarked.httpBody = pages.Guard() - formSize + alignof(FormData);
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase9hasUploadEv(&unmarked); }));
    unmarked.httpBody = nullptr;

    unsigned char* const last = pages.ReadOnly() - sizeof(Request);
    auto* request = new (last) Request(MakeRequest<Request>());
    _ZN7WebCore19ResourceRequestBase14setCachePolicyENS_26ResourceRequestCachePolicyE(request, 2);
    Require(request->cachePolicy == 2 && !request->platformRequestUpdated);
    std::destroy_at(request);
    Require(ThrowsNotImplemented([&] { _ZN7WebCore19ResourceRequestBase14setCachePolicyENS_26ResourceRequestCachePolicyE(last + alignof(Request), 2); }));

    auto source = MakeRequest<Request>();
    std::memset(last, 0xFF, sizeof(Request));
    Require(_ZNK7WebCore19ResourceRequestBase12isolatedCopyEv(last, &source) == last);
    Require(request->priority == 1 && !request->httpBody && !request->url.impl && !NodeIdentifier(*request) && !request->hiddenFromInspector);
    Require(request->isAppInitiated == !IsWebKit610());
    std::destroy_at(request);
    Require(ThrowsNotImplemented([&] { _ZNK7WebCore19ResourceRequestBase12isolatedCopyEv(last + alignof(Request), &source); }));
}

static void TestSizeOfRedirectResponse() {
    constexpr std::pair<std::uint32_t, std::size_t> programs[] = {{0x03000000u, 256}, {0x04000000u, 280}, {0x05000000u, 280}, {0x08000000u, 272}, {0x09000000u, 280}};
    GuardedPages pages;
    auto source = MakeLegacyRequest();
    for (const auto& [version, size] : programs) {
        ProgramSdkVersion::Set(version);
        const auto redirect = [&](std::size_t bytes) {
            const auto* response = reinterpret_cast<const NKWebKit::WebCoreAbi::ResourceResponseBase*>(pages.Guard() - bytes);
            return _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(&source, response, false);
        };
        const auto redirected = redirect(size);
        Require(!redirected.url.impl && redirected.resourceRequestUpdated);
        Require(ThrowsNotImplemented([&] { redirect(size - 8); }));
    }
    ProgramSdkVersion::Set(0x09000000u);
}

int main() {
    void* api[10] = {reinterpret_cast<void*>(&Allocate_nid_no_patch), reinterpret_cast<void*>(&Free_nid_no_patch),
        reinterpret_cast<void*>(&Calloc_nid_no_patch), reinterpret_cast<void*>(&Reallocate_nid_no_patch),
        reinterpret_cast<void*>(&Align_nid_no_patch), reinterpret_cast<void*>(&Realign_nid_no_patch), reinterpret_cast<void*>(&PosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api);
    ProgramSdkVersion::Set(0x09000000u);
    TestPartitionName();
    ForEachRequestLayout([]<typename Request>() {
        if constexpr (std::is_same_v<Request, LegacyResourceRequestBase>) {
            TestLegacyLayout();
            TestSetHTTPBody();
            TestHTTPHeaderFieldString();
        }
        TestClearPurposeAndReferrer<Request>();
        TestSetCachePartition<Request>();
        TestSetHTTPHeaderFields<Request>();
        TestFallbackArray<Request>();
        TestEqual<Request>();
        TestHTTPHeaderFieldsGetter<Request>();
        TestHTTPBodyHasUpload<Request>();
        TestRemoveCredentials<Request>();
        TestSetExistingHTTPReferrer<Request>();
        TestIsolatedCopy<Request>();
        TestSetAsIsolatedCopy<Request>();
        TestSizeOfRequest<Request>();
    });
    TestGuestPointers();
    TestHeaderStorage();
    TestReleasedSubstrings();
    TestRedirectStatusAndFlag();
    TestSizeOfRedirectResponse();
    Require(guestAllocations.empty());
    return 0;
}
