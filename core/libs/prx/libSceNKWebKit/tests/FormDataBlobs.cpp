#include "prx/libSceNKWebKit/tests/BlobSupport.hpp"
#include "prx/libSceNKWebKit/tests/CutGuest.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace BlobSupport;

using NKWebKit::BlobAbi::BlobData;
using NKWebKit::BlobAbi::LegacyBlobData;
using NKWebKit::SharedBufferAbi::DataSegment;
using NKWebKit::SharedBufferAbi::MappedFile;
using NKWebKit::SharedBufferAbi::Provider;
using NKWebKit::SharedBufferAbi::ProviderCallable;
using NKWebKit::SharedBufferAbi::ProviderCallableVtable;
using NKWebKit::SharedBufferAbi::SegmentKind;
using NKWebKit::SharedBufferAbi::SharedBuffer;
using NKWebKit::WebCoreAbi::FormData;
using NKWebKit::WebCoreAbi::FormDataElement;
using NKWebKit::WebCoreAbi::FormDataElementStorage;
using NKWebKit::WebCoreAbi::OptionalWallTime;
using NKWebKit::WtfAbi::String;
using FormDataRef = WebCore::Ref<FormData>;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "form data blob check failed at line %d\n", line);
    std::fflush(stderr);
    std::_Exit(1);
}
#define Require(value) Check((value), __LINE__)

constexpr std::uint32_t VersionsBefore600[] = {0x03000000, 0x05500000};
constexpr std::uint32_t VersionsFrom600[] = {0x06000000, 0x08600001, 0};
constexpr std::uint32_t Sdk900 = 0x09000000;
constexpr std::uint32_t BytesElement = 0;
constexpr std::uint32_t FileElement = 1;

constexpr auto lengthOf = &_ZNK7WebCore8FormData13lengthInBytesEv;
constexpr auto resolve = &_ZN7WebCore8FormData21resolveBlobReferencesEPNS_16BlobRegistryImplE;
constexpr auto asSharedBuffer = &_ZNK7WebCore8FormData14asSharedBufferEv;
constexpr auto appendFileRange = &_ZN7WebCore8FormData15appendFileRangeERKN3WTF6StringExxNS1_8OptionalINS1_8WallTimeEEE;
constexpr auto dataOf = &_ZNK7WebCore12SharedBuffer4dataEv;

ProgramBlobs& Program() {
    static ProgramStrategies strategies;
    static const bool isRegistered = (strategies.Register(), true);
    Require(isRegistered);
    return strategies.blobs;
}

void AppendData(const FormDataRef& formData, std::string_view data) {
    _ZN7WebCore8FormData10appendDataEPKvm(formData.m_ptr, data.data(), data.size());
}

void AppendBlob(const FormDataRef& formData, std::string_view address) {
    _ZN7WebCore8FormData10appendBlobERKN3WTF3URLE(formData.m_ptr, Address(address));
}

void AppendFile(const FormDataRef& formData, const std::string& path, std::int64_t start, std::int64_t length) {
    AppendBlob(formData, "blob:replaced");
    auto& element = formData.m_ptr->elements.buffer[formData.m_ptr->elements.size - 1];
    NKWebKit::WtfAbi::Release(element.storage.blob.url.impl);
    String name = Text(path);
    std::memset(&element.storage, 0x5A, sizeof(element.storage));
    element.storage.file.filename = std::exchange(name.impl, nullptr);
    element.storage.file.fileStart = start;
    element.storage.file.fileLength = length;
    element.index = FileElement;
}

const FormDataElement& ElementOf(const FormDataRef& formData, unsigned index) {
    Require(index < formData.m_ptr->elements.size);
    return formData.m_ptr->elements.buffer[index];
}

std::string BytesOf(const FormDataRef& formData, unsigned index) {
    const auto& element = ElementOf(formData, index);
    Require((element.index & 0xFF) == BytesElement);
    return {reinterpret_cast<const char*>(element.storage.bytes.buffer), element.storage.bytes.size};
}

void TestResolveWithoutBlobs() {
    const FormDataRef formData = _ZN7WebCore8FormData6createEv();
    Require(resolve(formData.m_ptr, nullptr).m_ptr == formData.m_ptr);
    AppendData(formData, "ab");
    AppendFile(formData, "/none/a", 1, 2);
    const FormDataRef resolved = resolve(formData.m_ptr, nullptr);
    Require(resolved.m_ptr == formData.m_ptr && formData.m_ptr->refCount == 2 && formData.m_ptr->elements.size == 2);
}

void TestResolve() {
    Registry registry;
    Parts parts;
    Parts none;
    registry.Register("blob:text", parts.Data("cd").Data("").Data("ef"), "");
    registry.Register("blob:empty", none, "");
    const FormDataRef formData = _ZN7WebCore8FormData6createEv();
    AppendData(formData, "ab");
    AppendFile(formData, "/none/a", 7, -1);
    AppendBlob(formData, "blob:missing");
    AppendBlob(formData, "blob:empty");
    AppendBlob(formData, "blob:text");
    AppendBlob(formData, "blob:text");
    AppendData(formData, "g");
    formData.m_ptr->alwaysStream = true;
    formData.m_ptr->identifier = 0x1234567890;
    auto& boundary = formData.m_ptr->boundary;
    boundary = {static_cast<std::uint8_t*>(_ZN3WTF10fastMallocEm(1)), 1, 1};

    ProgramBlobs& program = Program();
    program.implementation = nullptr;
    const auto check = [&](const FormDataRef& resolved, std::string_view text) {
        const FormData& result = *resolved.m_ptr;
        Require(&result != formData.m_ptr && result.refCount == 1 && result.alwaysStream && result.identifier == 0x1234567890);
        Require(!result.hasLengthInBytes && !result.boundary.size && result.elements.size == 3);
        Require(BytesOf(resolved, 0) == "ab" && BytesOf(resolved, 2) == text);
        const auto& file = ElementOf(resolved, 1);
        Require((file.index & 0xFF) == FileElement && !std::memcmp(&file.storage, &ElementOf(formData, 1).storage, sizeof(FormDataElementStorage)));
        Require(file.storage.file.filename->refCount == 4);
    };
    check(resolve(formData.m_ptr, registry.Get()), "cdefcdefg");
    check(resolve(formData.m_ptr, nullptr), "g");
    program.implementation = registry.Get();
    check(resolve(formData.m_ptr, nullptr), "cdefcdefg");
    program.implementation = nullptr;
    Require(formData.m_ptr->refCount == 1 && formData.m_ptr->elements.size == 7 && ElementOf(formData, 1).storage.file.filename->refCount == 2);
    Require(BytesOf(formData, 0) == "ab" && BytesOf(formData, 6) == "g");
}

template<typename TValue>
TValue ReadElement(const FormDataRef& formData, unsigned index, std::size_t offset) {
    TValue value;
    std::memcpy(&value, reinterpret_cast<const char*>(&ElementOf(formData, index)) + offset, sizeof(value));
    return value;
}

template<typename TBlob>
void TestResolveFiles(const Folder& folder, std::size_t timeOffset, std::size_t flagOffset) {
    folder.Write("resolved.txt", "0123456789");
    folder.Write("replacement.txt", "xyz");
    Registry registry;
    registry.Register("blob:files", "ab");
    auto& items = static_cast<TBlob*>(registry.Find("blob:files"))->items;
    items.Append(FileItem(folder.Guest("resolved.txt"), "", 3, 4));
    items.Append(FileItem(folder.Guest("resolved.txt"), folder.Guest("replacement.txt"), 1, -1));
    items.Append(FileItem("/none/a", "", 0, 5));
    const FormDataRef formData = _ZN7WebCore8FormData6createEv();
    AppendBlob(formData, "blob:files");
    const FormDataRef resolved = resolve(formData.m_ptr, registry.Get());
    Require(resolved.m_ptr->elements.size == 4 && BytesOf(resolved, 0) == "ab");
    const auto check = [&](unsigned index, const std::string& path, const String& name, std::int64_t start, std::int64_t length) {
        Require((ElementOf(resolved, index).index & 0xFF) == FileElement && ReadElement<const void*>(resolved, index, 0) == name.impl && Chars(name.impl) == path);
        Require(ReadElement<std::int64_t>(resolved, index, 8) == start && ReadElement<std::int64_t>(resolved, index, 16) == length && name.impl->refCount == 4);
    };
    check(1, folder.Guest("resolved.txt"), items[1].file.data->path, 3, 4);
    check(2, folder.Guest("replacement.txt"), items[2].file.data->replacementPath, 1, 3);
    check(3, "/none/a", items[3].file.data->path, 0, 5);
    const double time = items[1].file.data->expectedModificationTime;
    Require(time > 0 && ReadElement<double>(resolved, 1, timeOffset) == time && ReadElement<std::uint8_t>(resolved, 1, flagOffset) == 1);
    Require(ReadElement<std::uint8_t>(resolved, 2, flagOffset) == 1 && ReadElement<std::uint8_t>(resolved, 3, flagOffset) == 0);
    Require(lengthOf(resolved.m_ptr) == 14);
}

void TestResolveSlice() {
    Registry registry;
    Parts parts;
    registry.Register("blob:text", parts.Data("0123").Data("456789"), "");
    registry.RegisterSlice("blob:slice", "blob:text", 2, 7);
    const FormDataRef formData = _ZN7WebCore8FormData6createEv();
    AppendBlob(formData, "blob:slice");
    const FormDataRef resolved = resolve(formData.m_ptr, registry.Get());
    Require(resolved.m_ptr->elements.size == 1 && BytesOf(resolved, 0) == "23456");
}

void TestAsSharedBuffer() {
    const FormDataRef formData = _ZN7WebCore8FormData6createEv();
    const auto check = [&](std::string_view text) {
        const auto buffer = asSharedBuffer(formData.m_ptr);
        Require(buffer.data && buffer.data->refCount == 1 && buffer.data->isContiguous == 1 && buffer.data->size == text.size() && buffer.data->segments.Size() == 1);
        const auto& entry = buffer.data->segments[0];
        Require(!entry.beginPosition && entry.segment.data->refCount == 1 && entry.segment.data->kind == SegmentKind::Bytes && entry.segment.data->bytes.Size() == text.size());
        const auto* const bytes = dataOf(buffer.data);
        Require(bytes == entry.segment.data->bytes.begin() && !bytes == text.empty() && std::equal(text.begin(), text.end(), bytes));
    };
    check("");
    AppendData(formData, "abc");
    check("abc");
    AppendData(formData, std::string(40, 'd'));
    check("abc" + std::string(40, 'd'));
    AppendFile(formData, "/none/a", 0, 1);
    AppendData(formData, "e");
    Require(!asSharedBuffer(formData.m_ptr).data);

    const FormDataRef blob = _ZN7WebCore8FormData6createEv();
    AppendBlob(blob, "blob:a");
    Require(!asSharedBuffer(blob.m_ptr).data);
}

void TestOtherSegments() {
    static constexpr std::uint8_t content[] = {1, 2, 3};
    struct Source {
        ProviderCallable base;
        unsigned calls;

        static const std::uint8_t* APS5_VABI Data(ProviderCallable* self) {
            ++reinterpret_cast<Source*>(self)->calls;
            return content;
        }
    };
    static const ProviderCallableVtable vtable{{}, Source::Data};
    Source source{{&vtable}, 0};
    const auto read = [](SegmentKind kind, const auto& value) {
        SharedBuffer buffer;
        buffer.segments.Append({0, {}});
        auto* const segment = new DataSegment;
        buffer.segments[0].segment.data = segment;
        std::memcpy(static_cast<void*>(&segment->bytes), &value, sizeof(value));
        segment->kind = kind;
        const std::uint8_t* data = nullptr;
        const bool isRefused = RefusesGuest([&] { data = dataOf(&buffer); });
        new (static_cast<void*>(&segment->bytes)) decltype(segment->bytes);
        Require(isRefused == !data);
        return data;
    };
    Require(read(SegmentKind::MappedFile, MappedFile{content, 3}) == content);
    Require(read(SegmentKind::Provider, Provider{&source.base, nullptr}) == content && source.calls == 1);
    Require(!read(SegmentKind::Provider, Provider{nullptr, nullptr}));
}

void TestSharedBufferData() {
    SharedBuffer buffer;
    Require(!dataOf(&buffer));
    buffer.segments.Append({0, {}});
    auto* const segment = new DataSegment;
    buffer.segments[0].segment.data = segment;
    segment->bytes.Append(reinterpret_cast<const std::uint8_t*>("xy"), 2);
    Require(dataOf(&buffer) == segment->bytes.begin());
    TestOtherSegments();
    CutGuest<SharedBuffer> cut;
    Require(RefusesGuest([] { dataOf(nullptr); }) && RefusesGuest([&] { dataOf(cut.Get()); }) && cut.IsUntouched());
}

void TestNamesFrom600() {
    const FormDataRef formData = _ZN7WebCore8FormData6createEv();
    const SharedBuffer buffer;
    Require(RefusesGuest([&] { asSharedBuffer(formData.m_ptr); }) && RefusesGuest([&] { dataOf(&buffer); }));
}

void TestAppendFileRange() {
    const FormDataRef formData = _ZN7WebCore8FormData6createEv();
    const String path = Text("/none/a");
    const OptionalWallTime none;
    const OptionalWallTime time(1234.5);
    Require(lengthOf(formData.m_ptr) == 0 && formData.m_ptr->hasLengthInBytes);
    appendFileRange(formData.m_ptr, &path, 3, 40, &time);
    Require(!formData.m_ptr->hasLengthInBytes && lengthOf(formData.m_ptr) == 40);
    appendFileRange(formData.m_ptr, &path, -4, 2, &none);
    Require(lengthOf(formData.m_ptr) == 42 && path.impl->refCount == 6);
    const auto read = [&]<typename T>(unsigned index, std::size_t offset, T value) {
        std::memcpy(&value, reinterpret_cast<const char*>(&ElementOf(formData, index)) + offset, sizeof(value));
        return value;
    };
    for (unsigned index : {0U, 1U}) Require((ElementOf(formData, index).index & 0xFF) == FileElement && ElementOf(formData, index).storage.file.filename == path.impl);
    Require(read(0, 8, 0LL) == 3 && read(0, 16, 0LL) == 40 && read(0, 24, std::uint8_t{}) == 1 && read(0, 32, 0.0) == 1234.5);
    Require(read(1, 8, 0LL) == -4 && read(1, 16, 0LL) == 2 && read(1, 24, std::uint8_t{}) == 0);
    CutGuest<OptionalWallTime> cut;
    Require(RefusesGuest([&] { appendFileRange(formData.m_ptr, nullptr, 0, 1, &none); }) && RefusesGuest([&] { appendFileRange(formData.m_ptr, &path, 0, 1, nullptr); }));
    Require(RefusesGuest([&] { appendFileRange(formData.m_ptr, &path, 0, 1, cut.Get()); }) && formData.m_ptr->elements.size == 2 && path.impl->refCount == 6);
}

void TestFileRangeStops() {
    const FormDataRef formData = _ZN7WebCore8FormData6createEv();
    const String path = Text("/none/a");
    const OptionalWallTime none;
    Require(RefusesGuest([&] { appendFileRange(formData.m_ptr, &path, 0, 1, &none); }) && !formData.m_ptr->elements.size && path.impl->refCount == 2);
}

void TestLengthOfFiles(const Folder& folder, bool countsDirectories) {
    const auto length = [](const std::string& path) {
        const FormDataRef formData = _ZN7WebCore8FormData6createEv();
        AppendData(formData, "abc");
        AppendFile(formData, path, 0, -1);
        AppendFile(formData, path, 0, 5);
        return lengthOf(formData.m_ptr);
    };
    folder.Write("length.txt", std::string(1000, 'x'));
    folder.Write("empty.txt", "");
    FileStat status{};
    Require(stat_nid_postfix(folder.Guest("").c_str(), &status) == 0);
    Require(length(folder.Guest("length.txt")) == 1008 && length(folder.Guest("empty.txt")) == 8 && length(folder.Guest("missing.txt")) == 8 && length("") == 8);
    Require(length(folder.Guest("")) == 8 + (countsDirectories ? static_cast<std::uint64_t>(status.st_size) : 0));
}

void TestLengthOfBlobs() {
    ProgramBlobs& program = Program();
    const FormDataRef formData = _ZN7WebCore8FormData6createEv();
    AppendData(formData, "abc");
    AppendBlob(formData, "blob:a");
    AppendBlob(formData, "blob:b#part");
    program.asked.clear();
    program.isAskedOnMainThread = true;
    program.size = 0x100000000;
    Require(lengthOf(formData.m_ptr) == 0x200000003 && lengthOf(formData.m_ptr) == 0x200000003);
    Require(program.asked == std::vector<std::string>({"blob:a", "blob:b#part"}));

    AppendBlob(formData, "blob:c");
    program.asked.clear();
    std::uint64_t length = 0;
    std::thread worker([&] {
        length = lengthOf(formData.m_ptr);
        WKRunLoopStopMain();
    });
    WKRunLoopRunMain();
    worker.join();
    WKRunLoopInitializeMain();
    Require(length == 0x300000003 && program.isAskedOnMainThread && program.asked == std::vector<std::string>({"blob:a", "blob:b#part", "blob:c"}));
    Require(ElementOf(formData, 3).storage.blob.url.impl->refCount == 2);
}

void TestRegistryLength() {
    ProgramBlobs& program = Program();
    Registry registry;
    registry.Register("blob:text", "12345");
    program.implementation = registry.Get();
    const FormDataRef formData = _ZN7WebCore8FormData6createEv();
    AppendBlob(formData, "blob:text");
    AppendBlob(formData, "blob:missing");
    Require(lengthOf(formData.m_ptr) == 5);
    program.implementation = nullptr;
}

void TestFrom900() {
    ProgramBlobs& program = Program();
    const FormDataRef formData = _ZN7WebCore8FormData6createEv();
    AppendBlob(formData, "blob:a");
    Require(!resolve(formData.m_ptr, nullptr).m_ptr->elements.size);
    unsigned char implementation[64]{};
    Require(RefusesGuest([&] { resolve(formData.m_ptr, implementation); }));
    program.implementation = implementation;
    Require(RefusesGuest([&] { resolve(formData.m_ptr, nullptr); }));
    program.implementation = nullptr;
}

void TestCommon(std::uint32_t version, const Folder& folder) {
    Program().Use(version);
    TestResolveWithoutBlobs();
    TestLengthOfFiles(folder, version == VersionsBefore600[0] || version == VersionsBefore600[1]);
    TestLengthOfBlobs();
}

}

int main() {
    std::thread([] {
        std::this_thread::sleep_for(std::chrono::seconds(60));
        std::fprintf(stderr, "form data blob test timed out\n");
        std::fflush(stderr);
        std::_Exit(3);
    }).detach();
    const Folder folder("nkwebkit-form-data");
    ProgramSdkVersion::Set(VersionsBefore600[0]);
    _ZN3WTF20initializeMainThreadEv();
    WKRunLoopInitializeMain();
    for (const std::uint32_t version : VersionsBefore600) {
        TestCommon(version, folder);
        TestResolve();
        TestResolveFiles<LegacyBlobData>(folder, 32, 24);
        TestResolveSlice();
        TestRegistryLength();
        TestAppendFileRange();
        TestNamesFrom600();
    }
    for (const std::uint32_t version : VersionsFrom600) {
        TestCommon(version, folder);
        TestResolve();
        TestResolveFiles<BlobData>(folder, 24, 32);
        TestRegistryLength();
        TestAsSharedBuffer();
        TestSharedBufferData();
        TestFileRangeStops();
    }
    TestCommon(Sdk900, folder);
    TestAsSharedBuffer();
    TestSharedBufferData();
    TestFileRangeStops();
    TestFrom900();
    std::puts("libSceNKWebKit form data blob tests passed");
    return 0;
}
