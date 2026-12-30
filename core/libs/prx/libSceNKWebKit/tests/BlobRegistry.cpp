#include "prx/libSceNKWebKit/tests/BlobSupport.hpp"
#include "prx/libSceNKWebKit/tests/CutGuest.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <map>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using namespace BlobSupport;
using namespace NKWebKit::BlobAbi;

using NKWebKit::WtfAbi::GrowableVector;
using NKWebKit::WtfAbi::String;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "blob registry check failed at line %d\n", line);
    std::fflush(stderr);
    std::_Exit(1);
}
#define Require(value) Check((value), __LINE__)

constexpr std::uint32_t VersionsBefore600[] = {0x03000000, 0x05500000};
constexpr std::uint32_t VersionsFrom600[] = {0x06000000, 0x08600001, 0};
constexpr std::uint32_t Sdk900 = 0x09000000;

constexpr auto populate = &_ZN7WebCore16BlobRegistryImpl27populateBlobsForFileWritingERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEERNS2_INS0_18BlobForFileWritingELm0ES4_Lm16ES5_EE;
constexpr auto appendItems = &_ZN7WebCore16BlobRegistryImpl18appendStorageItemsEPNS_8BlobDataERKN3WTF6VectorINS_12BlobDataItemELm0ENS3_15CrashOnOverflowELm16ENS3_10FastMallocEEExx;
constexpr auto writeToFile = &_ZN7WebCore16BlobRegistryImpl19writeBlobToFilePathERKN3WTF3URLERKNS1_6StringEONS1_8FunctionIFvbEEE;
constexpr auto registerParts = &_ZN7WebCore16BlobRegistryImpl15registerBlobURLERKN3WTF3URLEONS1_6VectorINS_8BlobPartELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEERKNS1_6StringE;

struct Piece {
    std::string data;
    std::int64_t offset;
    std::int64_t length;

    bool operator==(const Piece&) const = default;
};

using Pieces = std::vector<Piece>;

template<typename TBlob>
Pieces PiecesOf(const void* blob) {
    Pieces pieces;
    for (const BlobItem& item : static_cast<const TBlob*>(blob)->items) {
        Require(item.type == 0 && !item.file.data && item.data.data);
        const auto& bytes = item.data.data->bytes;
        pieces.push_back({std::string(bytes.begin(), bytes.end()), item.offset, item.length});
    }
    return pieces;
}

template<typename TBlob>
void TestEmptyRegistry() {
    constexpr std::size_t size = std::is_same_v<TBlob, LegacyBlobData> ? 16 : 24;
    Registry registry;
    Require(registry.IsUntouchedFrom(size));
    Require(!registry.Find("blob:one") && registry.SizeOf("blob:one") == 0);
    registry.Unregister("blob:one");

    void* const copy = _ZN3WTF10fastMallocEm(size);
    _ZN7WebCore16BlobRegistryImplC2ERKS0_(copy, registry.Get());
    using Destructor = void(APS5_VABI*)(void*);
    const auto* const vtable = *static_cast<const Destructor* const*>(copy);
    Require(vtable == *static_cast<const Destructor* const*>(registry.Get()));
    vtable[1](copy);

    alignas(8) unsigned char storage[size];
    _ZN7WebCore16BlobRegistryImplC2Ev(storage);
    _ZN7WebCore16BlobRegistryImplD2Ev(storage);
    _ZN7WebCore16BlobRegistryImplC2Ev(storage);
    vtable[0](storage);
}

template<typename TBlob>
void TestParts() {
    Registry registry;
    registry.Register("blob:first", "0123456789");
    auto* const first = static_cast<TBlob*>(registry.Find("blob:first"));
    Require(first && first->refCount == 1 && Chars(first->contentType.impl) == "text/plain" && registry.SizeOf("blob:first") == 10);
    Require(PiecesOf<TBlob>(first) == Pieces({{"0123456789", 0, 10}}));
    if constexpr (!std::is_same_v<TBlob, LegacyBlobData>) {
        for (const auto& policy : {&first->embedderPolicy, &first->openerPolicy})
            Require(!policy->value && !policy->reportingEndpoint.impl && !policy->reportOnlyValue && !policy->reportOnlyReportingEndpoint.impl);
    }

    Parts parts;
    parts.Data("ab").Blob("blob:first").Blob("blob:missing").Data("").Data("cde");
    registry.Register("blob:second", parts, "a/b");
    Require(parts.vector.Size() == 5 && std::ranges::none_of(parts.vector, [](const BlobPart& part) { return part.data.begin(); }));
    auto* const second = static_cast<TBlob*>(registry.Find("blob:second"));
    Require(Chars(second->contentType.impl) == "a/b" && registry.SizeOf("blob:second") == 15);
    Require(PiecesOf<TBlob>(second) == Pieces({{"ab", 0, 2}, {"0123456789", 0, 10}, {"", 0, 0}, {"cde", 0, 3}}));
    Require(second->items[1].data.data == first->items[0].data.data && first->items[0].data.data->refCount == 2);

    Parts itself;
    registry.Register("blob:second", itself.Blob("blob:second").Blob("blob:second"), "");
    Require(registry.SizeOf("blob:second") == 30 && PiecesOf<TBlob>(registry.Find("blob:second")).size() == 8);
    Require(first->items[0].data.data->refCount == 3);
    registry.Unregister("blob:second");
    Require(!registry.Find("blob:second") && first->items[0].data.data->refCount == 1);
}

template<typename TBlob>
void TestCopy() {
    Registry registry;
    registry.Register("blob:first", "abc");
    auto* const first = static_cast<TBlob*>(registry.Find("blob:first"));
    {
        Registry copy(registry);
        Require(copy.Find("blob:first") == first && first->refCount == 2);
        copy.Unregister("blob:first");
        Require(!copy.Find("blob:first") && registry.Find("blob:first") == first && first->refCount == 1);
        copy.Register("blob:other", "x");
        Require(!registry.Find("blob:other"));
    }
    const Registry copy(registry);
    registry.Unregister("blob:first");
    Require(!registry.Find("blob:first") && copy.Find("blob:first") == first && first->refCount == 1);
}

void TestFragmentsBefore600() {
    Registry registry;
    registry.Register("blob:page#part", "abc");
    Require(!registry.Find("blob:page") && !registry.Find("blob:page#") && registry.SizeOf("blob:page#part") == 3);
    registry.Unregister("blob:page");
    Require(registry.Find("blob:page#part"));
    registry.Unregister("blob:page#part");
    Require(!registry.Find("blob:page#part"));
}

void TestReferences() {
    Registry registry;
    auto& references = static_cast<BlobRegistryImpl*>(registry.Get())->references;
    registry.Register("blob:page", "abc");
    registry.Register("blob:page", "abcd");
    Require(registry.SizeOf("blob:page") == 4 && registry.SizeOf("blob:page#part") == 4 && registry.Find("blob:page#") == registry.Find("blob:page"));
    const String key = Text("blob:page");
    Require(references.Find(key)->count == 1);
    ++references.Find(key)->count;

    Parts parts;
    registry.Register("blob:other", parts.Blob("blob:page#part"), "");
    Require(registry.SizeOf("blob:other") == 0);

    Registry copy(registry);
    registry.Unregister("blob:page#part");
    registry.Unregister("blob:page");
    Require(registry.SizeOf("blob:page") == 4 && references.Find(key)->count == 1);
    registry.Unregister("blob:page");
    Require(!registry.Find("blob:page") && !references.Find(key));
    registry.Unregister("blob:page");

    copy.Unregister("blob:page");
    Require(copy.Find("blob:page"));
    copy.Unregister("blob:page");
    Require(!copy.Find("blob:page"));
}

void TestLegacyRegistration() {
    Registry registry;
    Parts parts;
    registry.Register("blob:all", parts.Data("0123").Data("456789"), "image/png");
    registry.RegisterCopy("blob:copy", "blob:all");
    auto* const blob = static_cast<LegacyBlobData*>(registry.Find("blob:all"));
    Require(registry.Find("blob:copy") == blob && blob->refCount == 2);
    registry.RegisterCopy("blob:nothing", "blob:missing");
    Require(!registry.Find("blob:nothing"));
    registry.RegisterCopy("blob:copy", "blob:copy");
    registry.Unregister("blob:all");
    Require(!registry.Find("blob:all") && registry.Find("blob:copy") == blob && blob->refCount == 1);

    const auto slice = [&](long long start, long long end) {
        registry.RegisterSlice("blob:slice", "blob:copy", start, end);
        return PiecesOf<LegacyBlobData>(registry.Find("blob:slice"));
    };
    Require(slice(0, 10) == Pieces({{"0123", 0, 4}, {"456789", 0, 6}}) && slice(1, 3) == Pieces({{"0123", 1, 2}}));
    Require(slice(4, 5) == Pieces({{"456789", 0, 1}}) && slice(3, 6) == Pieces({{"0123", 3, 1}, {"456789", 0, 2}}));
    Require(slice(-7, -2) == Pieces({{"0123", 3, 1}, {"456789", 0, 4}}) && slice(9, 100) == Pieces({{"456789", 5, 1}}));
    Require(slice(10, 40).empty() && slice(9, 5).empty() && slice(-100, -50).empty() && slice(-100, 1) == Pieces({{"0123", 0, 1}}));
    Require(Chars(static_cast<LegacyBlobData*>(registry.Find("blob:slice"))->contentType.impl) == "image/png");
    registry.RegisterSlice("blob:none", "blob:missing", 0, 5);
    Require(!registry.Find("blob:none"));

    slice(2, 9);
    registry.RegisterSlice("blob:slice", "blob:slice", 1, 4);
    Require(PiecesOf<LegacyBlobData>(registry.Find("blob:slice")) == Pieces({{"0123", 3, 1}, {"456789", 0, 2}}));
}

std::int64_t SizeOf(const Pieces& pieces) {
    std::int64_t size = 0;
    for (const Piece& piece : pieces) size += piece.length;
    return size;
}

Pieces Range(const Pieces& pieces, std::int64_t start, std::int64_t end) {
    Pieces range;
    if (start >= end) return range;
    std::int64_t position = 0;
    for (const Piece& piece : pieces) {
        const std::int64_t from = std::max(start, position);
        const std::int64_t to = std::min(end, position + piece.length);
        if (position < end && (!start || position + piece.length > start)) range.push_back({piece.data, piece.offset + from - position, to - from});
        position += piece.length;
    }
    return range;
}

void TestRandomRegistration(std::uint32_t version) {
    constexpr unsigned steps = 4000;
    constexpr unsigned names = 24;
    constexpr std::size_t longest = 64;
    const bool isBefore600 = version && version < VersionsFrom600[0];
    Registry registry;
    std::map<std::string, Pieces> model;
    std::mt19937 random(version);
    const auto pick = [&](unsigned limit) { return static_cast<unsigned>(random() % limit); };
    const auto name = [&] { return "blob:" + std::to_string(pick(names)); };
    const auto piecesOf = [&](const void* blob) { return isBefore600 ? PiecesOf<LegacyBlobData>(blob) : PiecesOf<BlobData>(blob); };
    for (unsigned step = 0; step < steps; ++step) {
        const std::string target = name();
        const std::string source = name();
        const auto known = model.find(source);
        switch (pick(isBefore600 ? 5 : 3)) {
        case 0:
        case 1: {
            Parts parts;
            Pieces pieces;
            for (unsigned count = pick(4); count; --count) {
                const std::string other = name();
                const auto entry = model.find(other);
                if (pick(2)) {
                    parts.Blob(other);
                    if (entry != model.end()) pieces.insert(pieces.end(), entry->second.begin(), entry->second.end());
                    continue;
                }
                const std::string bytes(pick(12), static_cast<char>('a' + pick(26)));
                parts.Data(bytes);
                pieces.push_back({bytes, 0, static_cast<std::int64_t>(bytes.size())});
            }
            registry.Register(target, parts, "t");
            model[target] = std::move(pieces);
            break;
        }
        case 2:
            registry.Unregister(target);
            model.erase(target);
            break;
        case 3:
            registry.RegisterCopy(target, source);
            if (known != model.end()) model[target] = Pieces(known->second);
            break;
        case 4: {
            const long long start = static_cast<long long>(pick(60)) - 20;
            const long long end = static_cast<long long>(pick(60)) - 20;
            registry.RegisterSlice(target, source, start, end);
            if (known == model.end()) break;
            const std::int64_t size = SizeOf(known->second);
            const auto place = [size](std::int64_t value) { return std::clamp<std::int64_t>(value < 0 ? value + size : value, 0, size); };
            model[target] = Range(known->second, place(start), place(end));
            break;
        }
        }
        const auto entry = model.find(target);
        const void* const blob = registry.Find(target);
        Require(!blob == (entry == model.end()));
        if (!blob) continue;
        Require(piecesOf(blob) == entry->second && registry.SizeOf(target) == static_cast<unsigned long long>(SizeOf(entry->second)));
        if (entry->second.size() <= longest) continue;
        registry.Unregister(target);
        model.erase(entry);
    }
    const Registry copy(registry);
    for (unsigned index = 0; index < names; ++index) {
        const std::string address = "blob:" + std::to_string(index);
        const auto entry = model.find(address);
        for (const void* const blob : {registry.Find(address), copy.Find(address)}) Require(!blob == (entry == model.end()) && (!blob || piecesOf(blob) == entry->second));
    }
}

template<typename TBlob>
void TestAppendStorageItems() {
    Registry registry;
    Parts parts;
    registry.Register("blob:from", parts.Data("0123").Data("").Data("456789"), "");
    const auto& items = static_cast<TBlob*>(registry.Find("blob:from"))->items;
    const auto append = [&](long long offset, long long length) {
        registry.Register("blob:to", "ab");
        appendItems(registry.Get(), registry.Find("blob:to"), &items, offset, length);
        Pieces pieces = PiecesOf<TBlob>(registry.Find("blob:to"));
        Require(pieces.at(0) == Piece({"ab", 0, 2}));
        pieces.erase(pieces.begin());
        return pieces;
    };
    Require(append(0, 100) == Pieces({{"0123", 0, 4}, {"", 0, 0}, {"456789", 0, 6}}) && append(0, 4) == Pieces({{"0123", 0, 4}}));
    Require(append(4, 6) == Pieces({{"456789", 0, 6}}) && append(5, 2) == Pieces({{"456789", 1, 2}}));
    Require(append(2, 5) == Pieces({{"0123", 2, 2}, {"", 0, 0}, {"456789", 0, 3}}));
    Require(append(10, 3).empty() && append(50, 3).empty() && append(0, 0).empty() && append(0, -1).empty());
}

template<typename TBlob>
void TestPopulate() {
    Registry registry;
    Parts parts;
    registry.Register("blob:first", parts.Data("ab").Data("cde"), "");
    registry.Register("blob:second", "x");
    const auto describe = [&](std::initializer_list<std::string_view> addresses, bool isComplete) {
        GrowableVector<String> urls;
        for (const auto address : addresses) urls.Append(Text(address));
        GrowableVector<BlobForFileWriting> descriptions;
        Require(populate(registry.Get(), &urls, &descriptions) == isComplete);
        std::vector<std::pair<std::string, std::vector<std::string>>> result;
        for (const BlobForFileWriting& description : descriptions) {
            Require(description.blobURL.impl != urls[result.size()].impl);
            result.emplace_back(Chars(description.blobURL.impl), std::vector<std::string>{});
            for (const FilePathOrData& part : description.parts) {
                Require(!part.path.impl && part.data.data->refCount == 2);
                result.back().second.emplace_back(part.data.data->bytes.begin(), part.data.data->bytes.end());
            }
        }
        return result;
    };
    using Descriptions = decltype(describe({}, true));
    Require(describe({}, true).empty());
    Require(describe({"blob:second", "blob:first"}, true) == Descriptions({{"blob:second", {"x"}}, {"blob:first", {"ab", "cde"}}}));
    Require(describe({"blob:first", "blob:missing", "blob:second"}, false) == Descriptions({{"blob:first", {"ab", "cde"}}, {"blob:missing", {}}}));
    Require(static_cast<TBlob*>(registry.Find("blob:second"))->items[0].data.data->refCount == 1);
}

struct Completion {
    WriteCallable base{};
    std::optional<bool> success;
    bool isOnMainThread{false};
    unsigned destroyed{0};
    bool shallThrow{false};

    Completion() {
        static const WriteCallableVtable vtable{nullptr, Destroy, Call};
        base.vtable = &vtable;
    }
    static Completion& Of(WriteCallable* self) { return *reinterpret_cast<Completion*>(self); }
    static void APS5_VABI Destroy(WriteCallable* self) { ++Of(self).destroyed; }
    static void APS5_VABI Call(WriteCallable* self, std::uint32_t success) {
        Completion& completion = Of(self);
        Require(!completion.success && !completion.destroyed && success <= 1);
        completion.success = success;
        completion.isOnMainThread = _ZN3WTF12isMainThreadEv();
        WKRunLoopStopMain();
        if (completion.shallThrow) throw std::domain_error("completion");
    }
};

void RunMain() {
    WKRunLoopRunMain();
    WKRunLoopInitializeMain();
}

void StartWrite(Registry& registry, std::string_view address, const std::string& path, Completion& completion) {
    const String target = Text(path);
    WriteFunction function{&completion.base};
    writeToFile(registry.Get(), Address(address), &target, &function);
    Require(!function.callable && !completion.success && target.impl->refCount == 2);
}

bool Write(Registry& registry, std::string_view address, const std::string& path) {
    Completion completion;
    StartWrite(registry, address, path, completion);
    RunMain();
    Require(completion.success && completion.isOnMainThread && completion.destroyed == 1);
    return *completion.success;
}

int NextDescriptor(const Folder& folder) {
    constexpr int WriteMode = 1;
    int handle = _ZN3WTF14FileSystemImpl8openFileERKNS_6StringENS0_12FileOpenModeENS0_20FileAccessPermissionEb(Text(folder.Guest("next.txt")), WriteMode, true, false);
    const int descriptor = handle;
    Require(descriptor >= 0);
    _ZN3WTF14FileSystemImpl9closeFileERi(handle);
    return descriptor;
}

void TestWriteThread(const Folder& folder) {
    Registry registry;
    registry.Register("blob:text", "abcde");
    const int descriptor = NextDescriptor(folder);
    Completion completion;
    folder.Write("thread.txt", "old");
    StartWrite(registry, "blob:text", folder.Guest("thread.txt"), completion);
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (folder.Read("thread.txt") != "abcde" && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(folder.Read("thread.txt") == "abcde" && !completion.success);
    RunMain();
    Require(completion.success == true && NextDescriptor(folder) == descriptor);
}

template<typename TBlob>
void TestWriteToFile(const Folder& folder) {
    Registry registry;
    Parts parts;
    Parts none;
    registry.Register("blob:text", parts.Data("ab").Data("").Data("cde"), "");
    registry.Register("blob:empty", none, "");
    folder.Write("a.txt", "a longer content");
    Require(Write(registry, "blob:text", folder.Guest("a.txt")) && folder.Read("a.txt") == "abcde");
    Require(Write(registry, "blob:text", folder.Guest("b.txt")) && folder.Read("b.txt") == "abcde");
    Require(Write(registry, "blob:empty", folder.Guest("b.txt")) && folder.Has("b.txt") && folder.Read("b.txt").empty());
    Require(!Write(registry, "blob:text", folder.Guest("missing/a.txt")));
    Require(static_cast<TBlob*>(registry.Find("blob:text"))->items[0].data.data->refCount == 1);

    const String path = Text(folder.Guest("c.txt"));
    Completion missing;
    WriteFunction function{&missing.base};
    writeToFile(registry.Get(), Address("blob:missing"), &path, &function);
    Require(missing.success == false && function.callable == &missing.base && !missing.destroyed);

    const std::string large(3 << 20, 'x');
    registry.Register("blob:large", large);
    Completion first;
    Completion second;
    StartWrite(registry, "blob:large", folder.Guest("c.txt"), first);
    StartWrite(registry, "blob:text", folder.Guest("c.txt"), second);
    registry.Unregister("blob:large");
    registry.Unregister("blob:text");
    while (!second.success) RunMain();
    Require(first.success == true && second.success == true && first.destroyed == 1 && second.destroyed == 1 && folder.Read("c.txt") == "abcde");

    registry.Register("blob:large", large);
    Require(Write(registry, "blob:large", folder.Guest("c.txt")) && folder.Read("c.txt") == large);

    Completion throwing;
    throwing.shallThrow = true;
    StartWrite(registry, "blob:large", folder.Guest("d.txt"), throwing);
    bool isThrown = false;
    try {
        WKRunLoopRunMain();
    } catch (const std::domain_error&) {
        isThrown = true;
    }
    WKRunLoopInitializeMain();
    Require(isThrown && throwing.success == true && throwing.destroyed == 1);
    Require(Write(registry, "blob:empty", folder.Guest("d.txt")) && folder.Read("d.txt").empty());
}

template<typename TBlob>
void TestFiles(const Folder& folder) {
    folder.Write("part.txt", "0123456789");
    folder.Write("replacement.txt", "xyz");
    Registry registry;
    registry.Register("blob:file", "ab");
    auto& blob = *static_cast<TBlob*>(registry.Find("blob:file"));
    blob.items.Append(FileItem(folder.Guest("part.txt"), "", 0, -1));
    blob.items.Append(FileItem(folder.Guest("part.txt"), folder.Guest("replacement.txt"), 1, 2));
    auto* const whole = blob.items[1].file.data;
    auto* const replaced = blob.items[2].file.data;
    Require(registry.SizeOf("blob:file") == 14 && whole->refCount == 1);

    Parts parts;
    registry.Register("blob:other", parts.Data("c").Blob("blob:file"), "");
    auto& other = *static_cast<TBlob*>(registry.Find("blob:other"));
    const auto isFile = [](const BlobItem& item, const void* file, std::int64_t offset, std::int64_t length) {
        return item.type == 1 && !item.data.data && item.file.data == file && item.offset == offset && item.length == length;
    };
    Require(other.items.Size() == 4 && isFile(other.items[2], whole, 0, -1) && isFile(other.items[3], replaced, 1, 2) && whole->refCount == 2);
    Require(registry.SizeOf("blob:other") == 15);

    BlobItems& target = other.items;
    appendItems(registry.Get(), &other, &blob.items, 5, 4);
    Require(target.Size() == 5 && isFile(target[4], whole, 3, 4) && whole->refCount == 3);
    appendItems(registry.Get(), &other, &blob.items, 11, 100);
    Require(target.Size() == 7 && isFile(target[5], whole, 9, 1) && isFile(target[6], replaced, 1, 2));
    appendItems(registry.Get(), &other, &blob.items, 13, 100);
    Require(target.Size() == 8 && isFile(target[7], replaced, 2, 1) && whole->refCount == 4 && replaced->refCount == 4);

    GrowableVector<String> urls;
    urls.Append(Text("blob:file"));
    {
        GrowableVector<BlobForFileWriting> descriptions;
        Require(populate(registry.Get(), &urls, &descriptions) && descriptions.Size() == 1 && descriptions[0].parts.Size() == 3);
        const auto& described = descriptions[0].parts;
        Require(!described[0].path.impl && described[0].data.data == blob.items[0].data.data && !described[1].data.data && !described[2].data.data);
        Require(Chars(described[1].path.impl) == folder.Guest("part.txt") && Chars(described[2].path.impl) == folder.Guest("replacement.txt"));
        Require(described[1].path.impl != whole->path.impl && described[1].path.impl->refCount == 2 && whole->path.impl->refCount == 2);
    }

    Require(Write(registry, "blob:file", folder.Guest("joined.txt")) && folder.Read("joined.txt") == "ab0123456789xyz");
    registry.Unregister("blob:file");
    Require(whole->refCount == 3 && replaced->refCount == 3 && folder.Has("replacement.txt"));
    registry.Unregister("blob:other");
    Require(!folder.Has("replacement.txt") && folder.Has("part.txt"));

    registry.Register("blob:missing", "ab");
    static_cast<TBlob*>(registry.Find("blob:missing"))->items.Append(FileItem(folder.Guest("none.txt"), "", 0, -1));
    Require(registry.SizeOf("blob:missing") == 2 && !Write(registry, "blob:missing", folder.Guest("joined.txt")) && folder.Read("joined.txt") == "ab");
}

void TestSliceOfFile(const Folder& folder) {
    folder.Write("part.txt", "0123456789");
    Registry registry;
    registry.Register("blob:file", "ab");
    static_cast<LegacyBlobData*>(registry.Find("blob:file"))->items.Append(FileItem(folder.Guest("part.txt"), "", 2, -1));
    registry.RegisterSlice("blob:slice", "blob:file", 1, -4);
    const BlobItems& items = static_cast<LegacyBlobData*>(registry.Find("blob:slice"))->items;
    Require(items.Size() == 2 && items[1].type == 1 && items[1].offset == 2 && items[1].length == 6 && registry.SizeOf("blob:slice") == 7);
}

void TestNamesOf610() {
    Registry registry;
    registry.Register("blob:one", "ab");
    Require(RefusesGuest([&] { registry.RegisterCopy("blob:two", "blob:one"); }) && RefusesGuest([&] { registry.RegisterSlice("blob:two", "blob:one", 0, 1); }));
    Require(!registry.Find("blob:two"));
}

void TestFrom900() {
    ProgramSdkVersion::Set(Sdk900);
    alignas(8) unsigned char storage[64]{};
    const Address address("blob:one");
    const String text = Text("x");
    Parts parts;
    BlobItems items;
    GrowableVector<String> urls;
    GrowableVector<BlobForFileWriting> descriptions;
    Completion completion;
    WriteFunction function{&completion.base};
    Require(RefusesGuest([&] { _ZN7WebCore16BlobRegistryImplC1Ev(storage); }) && RefusesGuest([&] { _ZN7WebCore16BlobRegistryImplC2Ev(storage); }));
    Require(RefusesGuest([&] { _ZN7WebCore16BlobRegistryImplC1ERKS0_(storage, storage); }) && RefusesGuest([&] { _ZN7WebCore16BlobRegistryImplC2ERKS0_(storage, storage); }));
    Require(RefusesGuest([&] { _ZN7WebCore16BlobRegistryImplD0Ev(storage); }) && RefusesGuest([&] { _ZN7WebCore16BlobRegistryImplD1Ev(storage); }) && RefusesGuest([&] { _ZN7WebCore16BlobRegistryImplD2Ev(storage); }));
    Require(RefusesGuest([&] { _ZNK7WebCore16BlobRegistryImpl18getBlobDataFromURLERKN3WTF3URLE(storage, address); }) && RefusesGuest([&] { _ZN7WebCore16BlobRegistryImpl8blobSizeERKN3WTF3URLE(storage, address); }));
    Require(RefusesGuest([&] { _ZN7WebCore16BlobRegistryImpl17unregisterBlobURLERKN3WTF3URLE(storage, address); }) && RefusesGuest([&] { registerParts(storage, address, &parts.vector, &text); }));
    Require(RefusesGuest([&] { appendItems(storage, storage, &items, 0, 1); }) && RefusesGuest([&] { populate(storage, &urls, &descriptions); }) && RefusesGuest([&] { writeToFile(storage, address, &text, &function); }));
    Require(std::ranges::all_of(storage, [](unsigned char value) { return !value; }) && function.callable);
}

void TestProgramRegistry() {
    static ProgramStrategies strategies;
    Require(RefusesGuest([] { _ZN7WebCore12blobRegistryEv(); }));
    strategies.Register();
    for (const std::uint32_t version : {VersionsBefore600[0], VersionsFrom600[0], Sdk900}) {
        ProgramSdkVersion::Set(version);
        Require(_ZN7WebCore12blobRegistryEv() == &strategies.blobs && _ZN7WebCore12blobRegistryEv() == &strategies.blobs);
        Require(strategies.created == 1 && strategies.base.blobRegistry == &strategies.blobs);
        strategies.created = 0;
        strategies.base.blobRegistry = nullptr;
    }
}

template<typename TImplementation>
void TestArguments() {
    using Blob = typename TImplementation::Blob;
    Registry registry;
    registry.Register("blob:one", "ab");
    void* const self = registry.Get();
    const Address address("blob:one");
    const String text = Text("x");
    Parts parts;
    BlobItems items;
    GrowableVector<String> urls;
    GrowableVector<BlobForFileWriting> descriptions;
    Completion completion;
    WriteFunction function{&completion.base};
    WriteFunction empty{nullptr};
    CutGuest<TImplementation> cutSelf;
    CutGuest<NKWebKit::WtfAbi::URL> cutAddress;
    CutGuest<Blob> cutBlob;
    CutGuest<BlobItems> cutItems;
    CutGuest<GrowableVector<BlobPart>> cutParts;
    CutGuest<GrowableVector<String>> cutUrls;
    CutGuest<GrowableVector<BlobForFileWriting>> cutDescriptions;
    alignas(8) unsigned char storage[sizeof(TImplementation)];
    for (void* const wrong : {static_cast<void*>(nullptr), static_cast<void*>(cutSelf.Get())}) {
        Require(RefusesGuest([&] { _ZN7WebCore16BlobRegistryImplC1Ev(wrong); }) && RefusesGuest([&] { _ZN7WebCore16BlobRegistryImplD1Ev(wrong); }) && RefusesGuest([&] { _ZN7WebCore16BlobRegistryImplD0Ev(wrong); }));
        Require(RefusesGuest([&] { _ZN7WebCore16BlobRegistryImplC1ERKS0_(wrong, self); }) && RefusesGuest([&] { _ZN7WebCore16BlobRegistryImplC1ERKS0_(storage, wrong); }));
        Require(RefusesGuest([&] { _ZNK7WebCore16BlobRegistryImpl18getBlobDataFromURLERKN3WTF3URLE(wrong, address); }) && RefusesGuest([&] { _ZN7WebCore16BlobRegistryImpl8blobSizeERKN3WTF3URLE(wrong, address); }));
        Require(RefusesGuest([&] { _ZN7WebCore16BlobRegistryImpl17unregisterBlobURLERKN3WTF3URLE(wrong, address); }) && RefusesGuest([&] { registerParts(wrong, address, &parts.vector, &text); }));
        Require(RefusesGuest([&] { appendItems(wrong, registry.Find("blob:one"), &items, 0, 1); }) && RefusesGuest([&] { populate(wrong, &urls, &descriptions); }) && RefusesGuest([&] { writeToFile(wrong, address, &text, &function); }));
    }
    for (const auto* const wrong : {static_cast<const NKWebKit::WtfAbi::URL*>(nullptr), static_cast<const NKWebKit::WtfAbi::URL*>(cutAddress.Get())}) {
        Require(RefusesGuest([&] { _ZNK7WebCore16BlobRegistryImpl18getBlobDataFromURLERKN3WTF3URLE(self, wrong); }) && RefusesGuest([&] { _ZN7WebCore16BlobRegistryImpl8blobSizeERKN3WTF3URLE(self, wrong); }));
        Require(RefusesGuest([&] { _ZN7WebCore16BlobRegistryImpl17unregisterBlobURLERKN3WTF3URLE(self, wrong); }) && RefusesGuest([&] { registerParts(self, wrong, &parts.vector, &text); }) && RefusesGuest([&] { writeToFile(self, wrong, &text, &function); }));
    }
    Require(RefusesGuest([&] { registerParts(self, address, nullptr, &text); }) && RefusesGuest([&] { registerParts(self, address, cutParts.Get(), &text); }) && RefusesGuest([&] { registerParts(self, address, &parts.vector, nullptr); }));
    Require(RefusesGuest([&] { appendItems(self, nullptr, &items, 0, 1); }) && RefusesGuest([&] { appendItems(self, cutBlob.Get(), &items, 0, 1); }));
    Require(RefusesGuest([&] { appendItems(self, registry.Find("blob:one"), nullptr, 0, 1); }) && RefusesGuest([&] { appendItems(self, registry.Find("blob:one"), cutItems.Get(), 0, 1); }));
    Require(RefusesGuest([&] { populate(self, nullptr, &descriptions); }) && RefusesGuest([&] { populate(self, cutUrls.Get(), &descriptions); }));
    Require(RefusesGuest([&] { populate(self, &urls, nullptr); }) && RefusesGuest([&] { populate(self, &urls, cutDescriptions.Get()); }));
    Require(RefusesGuest([&] { writeToFile(self, address, nullptr, &function); }) && RefusesGuest([&] { writeToFile(self, address, &text, nullptr); }));
    bool isFault = false;
    try {
        writeToFile(self, address, &text, &empty);
    } catch (const std::exception&) {
        isFault = true;
    }
    Require(isFault && function.callable && !completion.success && registry.SizeOf("blob:one") == 2);
    Require(cutSelf.IsUntouched() && cutBlob.IsUntouched() && cutParts.IsUntouched() && cutDescriptions.IsUntouched());
}

template<typename TImplementation>
void TestVersion(std::uint32_t version, const Folder& folder) {
    using Blob = typename TImplementation::Blob;
    ProgramSdkVersion::Set(version);
    TestEmptyRegistry<Blob>();
    TestParts<Blob>();
    TestCopy<Blob>();
    TestRandomRegistration(version);
    TestAppendStorageItems<Blob>();
    TestPopulate<Blob>();
    TestWriteToFile<Blob>(folder);
    TestWriteThread(folder);
    TestFiles<Blob>(folder);
    TestArguments<TImplementation>();
}

}

int main() {
    std::thread([] {
        std::this_thread::sleep_for(std::chrono::seconds(60));
        std::fprintf(stderr, "blob registry test timed out\n");
        std::fflush(stderr);
        std::_Exit(3);
    }).detach();
    const Folder folder("nkwebkit-blobs");
    ProgramSdkVersion::Set(VersionsBefore600[0]);
    _ZN3WTF20initializeMainThreadEv();
    WKRunLoopInitializeMain();
    TestProgramRegistry();
    for (const std::uint32_t version : VersionsBefore600) {
        TestVersion<LegacyBlobRegistryImpl>(version, folder);
        TestFragmentsBefore600();
        TestSliceOfFile(folder);
        TestLegacyRegistration();
    }
    for (const std::uint32_t version : VersionsFrom600) {
        TestVersion<BlobRegistryImpl>(version, folder);
        TestReferences();
        TestNamesOf610();
    }
    TestFrom900();
    std::puts("libSceNKWebKit blob registry tests passed");
    return 0;
}
