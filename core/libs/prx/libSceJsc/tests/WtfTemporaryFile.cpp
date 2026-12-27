#include "prx/libSceJsc/libSceJsc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <new>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace Jsc::WtfAbi;

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF::FileSystemImpl::openTemporaryFile check failed at line %d\n", line);
        std::exit(1);
    }
}

#define Require(value) Check((value), __LINE__)

std::set<void*> liveAllocations;

void* TestAllocate(std::size_t size) {
    void* pointer = std::malloc(size);
    liveAllocations.insert(pointer);
    return pointer;
}

void TestDeallocate(void* pointer) {
    Require(liveAllocations.erase(pointer) == 1);
    std::free(pointer);
}

const PersistenceAllocator allocator{&TestAllocate, &TestDeallocate};

void* FailingAllocate(std::size_t) {
    return nullptr;
}

const PersistenceAllocator failingAllocator{&FailingAllocate, &TestDeallocate};

constexpr std::size_t TemplateLength = 6;

struct Opened {
    int handle;
    StringImpl* path;
};

Opened Open(const StringHandle& prefix) {
    StringHandle result{reinterpret_cast<StringImpl*>(0x1)};
    int handle = 12345;
    const StringHandle suffix{nullptr};
    Require(_ZN3WTF14FileSystemImpl17openTemporaryFileERKNS_6StringERiS3_(&result, &prefix, &handle, &suffix) == &result);
    return {handle, result.impl};
}

std::string Bytes8(const StringImpl* string) {
    Require((string->hashAndFlags & StringImplFlag8Bit) != 0);
    return std::string(static_cast<const char*>(string->data), string->length);
}

std::u16string Units16(const StringImpl* string) {
    Require((string->hashAndFlags & StringImplFlag8Bit) == 0);
    return std::u16string(static_cast<const char16_t*>(string->data), string->length);
}

void CloseAndRelease(const Opened& opened) {
    Require(close_nid_postfix(opened.handle) == 0);
    if (opened.path) TestDeallocate(opened.path);
}

std::string CheckAsciiPath(const Opened& opened, const std::string& directory, const std::string& prefix, const std::filesystem::path& hostDirectory) {
    Require(opened.handle >= 0);
    Require(opened.path != nullptr);
    Require(opened.path->refCount == 2);
    const std::string path = Bytes8(opened.path);
    const std::string expectedStart = directory + "/" + prefix;
    Require(path.size() == expectedStart.size() + TemplateLength);
    Require(path.compare(0, expectedStart.size(), expectedStart) == 0);
    Require(path.compare(expectedStart.size(), TemplateLength, "XXXXXX") != 0);
    const auto name = path.substr(directory.size() + 1);
    Require(std::filesystem::is_regular_file(hostDirectory / name));
#ifndef _WIN32
    const auto permissions = std::filesystem::status(hostDirectory / name).permissions();
    Require(permissions == (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write));
#endif
    return name;
}

void TestAsciiPrefix(const std::filesystem::path& root) {
    const char characters[] = "jsc";
    StringImpl impl{2, 3, characters, StringImplFlag8Bit};
    const Opened first = Open(StringHandle{&impl});
    const std::string firstName = CheckAsciiPath(first, "/jsc-temporary", "jsc", root);
    const char payload[] = "temporary";
    Require(write_nid_postfix(first.handle, payload, sizeof(payload)) == static_cast<std::int64_t>(sizeof(payload)));
    const Opened second = Open(StringHandle{&impl});
    const std::string secondName = CheckAsciiPath(second, "/jsc-temporary", "jsc", root);
    Require(firstName != secondName);
    Require(std::filesystem::file_size(root / firstName) == sizeof(payload));
    CloseAndRelease(first);
    CloseAndRelease(second);
}

void TestNullAndEmptyPrefix(const std::filesystem::path& root) {
    const Opened nullPrefix = Open(StringHandle{nullptr});
    CheckAsciiPath(nullPrefix, "/jsc-temporary", "", root);
    CloseAndRelease(nullPrefix);
    StringImpl empty{2, 0, nullptr, StringImplFlag8Bit};
    const Opened emptyPrefix = Open(StringHandle{&empty});
    CheckAsciiPath(emptyPrefix, "/jsc-temporary", "", root);
    CloseAndRelease(emptyPrefix);
}

void TestWidePrefix(const std::filesystem::path& root) {
    const char16_t characters[] = u"wide";
    StringImpl impl{2, 4, characters, 0};
    const Opened opened = Open(StringHandle{&impl});
    CheckAsciiPath(opened, "/jsc-temporary", "wide", root);
    CloseAndRelease(opened);
    const char embedded[] = {'a', '\0', 'b'};
    StringImpl truncated{2, 3, embedded, StringImplFlag8Bit};
    const Opened cut = Open(StringHandle{&truncated});
    CheckAsciiPath(cut, "/jsc-temporary", "a", root);
    CloseAndRelease(cut);
}

#ifdef __linux__
void TestNonAsciiPrefix(const std::filesystem::path& root) {
    const unsigned char latin1[] = {0xe9};
    StringImpl latin1Impl{2, 1, latin1, StringImplFlag8Bit};
    const Opened fromLatin1 = Open(StringHandle{&latin1Impl});
    Require(fromLatin1.handle >= 0);
    Require(fromLatin1.path != nullptr);
    const std::u16string latin1Path = Units16(fromLatin1.path);
    Require(latin1Path.compare(0, 16, u"/jsc-temporary/\u00e9") == 0);
    Require(latin1Path.size() == 16 + TemplateLength);
    Require(std::filesystem::is_regular_file(root / std::string("\xc3\xa9" + std::string(latin1Path.begin() + 16, latin1Path.end()))));
    CloseAndRelease(fromLatin1);

    const char16_t middle[] = {static_cast<char16_t>(0xDC00), u'x'};
    StringImpl middleImpl{2, 2, middle, 0};
    const Opened replaced = Open(StringHandle{&middleImpl});
    Require(replaced.handle >= 0);
    Require(replaced.path != nullptr);
    Require(Units16(replaced.path).compare(0, 17, u"/jsc-temporary/\uFFFDx") == 0);
    CloseAndRelease(replaced);
}
#endif

template<typename TException, typename TFunction>
bool Throws(TFunction function) {
    try {
        function();
    } catch (const TException&) {
        return true;
    }
    return false;
}

std::size_t EntryCount(const std::filesystem::path& root) {
    return static_cast<std::size_t>(std::distance(std::filesystem::directory_iterator(root), std::filesystem::directory_iterator()));
}

void TestFailures(const std::filesystem::path& root) {
    const std::size_t entries = EntryCount(root);
    const std::string longPrefix(1100, 'a');
    StringImpl longImpl{2, static_cast<unsigned>(longPrefix.size()), longPrefix.data(), StringImplFlag8Bit};
    const Opened tooLong = Open(StringHandle{&longImpl});
    Require(tooLong.handle == -1);
    Require(tooLong.path == nullptr);

    const std::string over(1024 - std::strlen("/jsc-temporary/") - TemplateLength, 'b');
    StringImpl overImpl{2, static_cast<unsigned>(over.size()), over.data(), StringImplFlag8Bit};
    const Opened overflow = Open(StringHandle{&overImpl});
    Require(overflow.handle == -1);
    Require(overflow.path == nullptr);

    Require(setenv_nid_postfix("TMPDIR", "/jsc-temporary/absent", 1) == 0);
    const char characters[] = "jsc";
    StringImpl impl{2, 3, characters, StringImplFlag8Bit};
    const Opened missing = Open(StringHandle{&impl});
    Require(missing.handle == -1);
    Require(missing.path == nullptr);
    Require(setenv_nid_postfix("TMPDIR", "/jsc-temporary", 1) == 0);
    Require(EntryCount(root) == entries);

    StringHandle result{};
    int handle = 0;
    const StringHandle prefix{&impl};
    Require(Throws<std::invalid_argument>([&] { _ZN3WTF14FileSystemImpl17openTemporaryFileERKNS_6StringERiS3_(nullptr, &prefix, &handle, &prefix); }));
    Require(Throws<std::invalid_argument>([&] { _ZN3WTF14FileSystemImpl17openTemporaryFileERKNS_6StringERiS3_(&result, nullptr, &handle, &prefix); }));
    Require(Throws<std::invalid_argument>([&] { _ZN3WTF14FileSystemImpl17openTemporaryFileERKNS_6StringERiS3_(&result, &prefix, nullptr, &prefix); }));
    Require(EntryCount(root) == entries);
}

void TestPathAllocationFailure(const std::filesystem::path& root) {
    const std::size_t entries = EntryCount(root);
    const char characters[] = "jsc";
    StringImpl impl{2, 3, characters, StringImplFlag8Bit};
    const StringHandle prefix{&impl};
    StringHandle result{};
    int handle = 12345;
    RegisterPersistenceAllocator_nid_no_patch(&failingAllocator);
    errno = 77;
    Require(Throws<std::bad_alloc>([&] { _ZN3WTF14FileSystemImpl17openTemporaryFileERKNS_6StringERiS3_(&result, &prefix, &handle, &prefix); }));
    Require(errno == 77);
    RegisterPersistenceAllocator_nid_no_patch(&allocator);
    Require(handle == 12345);
    Require(result.impl == nullptr);
    Require(EntryCount(root) == entries);
}

} // namespace

int main() {
    RegisterPersistenceAllocator_nid_no_patch(&allocator);
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto root = std::filesystem::current_path() / ("jsc-temporary-file-" + stamp);
    const auto defaultRoot = std::filesystem::current_path() / ("jsc-temporary-default-" + stamp);
    Require(std::filesystem::create_directory(root));
    Require(std::filesystem::create_directory(defaultRoot));
    const auto hostRoot = root.u8string();
    const auto hostDefaultRoot = defaultRoot.u8string();
    AddPathAlias_nid_no_patch("/jsc-temporary", reinterpret_cast<const char*>(hostRoot.c_str()));
    AddPathAlias_nid_no_patch("/tmp", reinterpret_cast<const char*>(hostDefaultRoot.c_str()));

    Require(unsetenv_nid_postfix("TMPDIR") == 0);
    const char characters[] = "default";
    StringImpl impl{2, 7, characters, StringImplFlag8Bit};
    const Opened fallback = Open(StringHandle{&impl});
    CheckAsciiPath(fallback, "/tmp", "default", defaultRoot);
    CloseAndRelease(fallback);

    Require(setenv_nid_postfix("TMPDIR", "/jsc-temporary", 1) == 0);
    TestAsciiPrefix(root);
    TestNullAndEmptyPrefix(root);
    TestWidePrefix(root);
#ifdef __linux__
    TestNonAsciiPrefix(root);
#endif
    TestFailures(root);
    TestPathAllocationFailure(root);

    RegisterPersistenceAllocator_nid_no_patch(nullptr);
    const StringHandle prefix{&impl};
    StringHandle result{};
    int handle = 0;
    Require(Throws<std::runtime_error>([&] { _ZN3WTF14FileSystemImpl17openTemporaryFileERKNS_6StringERiS3_(&result, &prefix, &handle, &prefix); }));
    Require(liveAllocations.empty());
    std::filesystem::remove_all(root);
    std::filesystem::remove_all(defaultRoot);
    return 0;
}
