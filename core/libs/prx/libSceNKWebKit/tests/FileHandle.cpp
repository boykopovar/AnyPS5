#include "prx/libSceNKWebKit/include/FileHandleExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/tests/CutGuest.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

using NKWebKit::WebCoreAbi::FileHandle;
using NKWebKit::WtfAbi::String;

static constexpr std::int32_t Read = 0;
static constexpr std::int32_t Truncate = 1;
static constexpr std::int32_t ReadWrite = 2;

static void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "FileHandle check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

static String Make(const char* text) {
    return _ZN3WTF6String8fromUTF8EPKh(reinterpret_cast<const unsigned char*>(text));
}

static bool Open(FileHandle& handle, const String& path, std::int32_t mode) {
    return _ZN7WebCore10FileHandle4openERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeE(&handle, path, mode);
}

static int ProcessId() {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

struct Storage {
    alignas(FileHandle) std::byte bytes[sizeof(FileHandle)];

    Storage() { std::memset(bytes, 0xAA, sizeof(bytes)); }
    FileHandle* Get() { return reinterpret_cast<FileHandle*>(bytes); }
};

static void TestUnreachableObjects() {
    const String path = Make("/none");
    CutGuest<FileHandle> cut;
    CutGuest<String> cutPath;
    FileHandle handle;
    char data[4]{};
    const auto refusesHandle = [&](auto function) { Require(RefusesGuest([&] { function(cut.Get()); }) && cut.IsUntouched()); };
    refusesHandle(&_ZN7WebCore10FileHandleC1Ev);
    refusesHandle(&_ZN7WebCore10FileHandleC2Ev);
    refusesHandle(&_ZN7WebCore10FileHandleD1Ev);
    refusesHandle(&_ZN7WebCore10FileHandleD2Ev);
    refusesHandle(&_ZNK7WebCore10FileHandlecvbEv);
    refusesHandle(&_ZN7WebCore10FileHandle4openEv);
    refusesHandle(&_ZN7WebCore10FileHandle5closeEv);
    refusesHandle([&](FileHandle* self) { _ZN7WebCore10FileHandle4readEPvi(self, data, 4); });
    refusesHandle([&](FileHandle* self) { _ZN7WebCore10FileHandle5writeEPKvi(self, data, 4); });
    refusesHandle([&](FileHandle* self) { _ZN7WebCore10FileHandle6printfEPKcz(self, "%d", 1); });
    refusesHandle([&](FileHandle* self) { Open(*self, path, Read); });
    Require(RefusesGuest([&] { Open(handle, *cutPath, Read); }));
    for (const auto construct : {&_ZN7WebCore10FileHandleC1ERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeE, &_ZN7WebCore10FileHandleC2ERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeE}) {
        refusesHandle([&](FileHandle* self) { construct(self, path, Read); });
        Require(RefusesGuest([&] { construct(&handle, *cutPath, Read); }));
    }
    for (const auto construct : {&_ZN7WebCore10FileHandleC1ERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeENS1_9OptionSetINS5_12FileLockModeEEE, &_ZN7WebCore10FileHandleC2ERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeENS1_9OptionSetINS5_12FileLockModeEEE}) {
        refusesHandle([&](FileHandle* self) { construct(self, path, Read, 1); });
        Require(RefusesGuest([&] { construct(&handle, *cutPath, Read, 1); }));
    }
    for (const auto move : {&_ZN7WebCore10FileHandleC1EOS0_, &_ZN7WebCore10FileHandleC2EOS0_}) {
        refusesHandle([&](FileHandle* self) { move(self, handle); });
        Require(RefusesGuest([&] { move(&handle, *cut); }));
    }
    refusesHandle([&](FileHandle* self) { _ZN7WebCore10FileHandleaSEOS0_(self, handle); });
    Require(RefusesGuest([&] { _ZN7WebCore10FileHandleaSEOS0_(&handle, *cut); }) && !handle.path.impl && handle.handle == -1);
}

int main() {
    ProgramSdkVersion::Set(0x09000000);
    const std::string name = "nkwebkit-file-handle-" + std::to_string(ProcessId()) + ".bin";
    const std::filesystem::path file = std::filesystem::temp_directory_path() / name;
    std::ofstream(file, std::ios::binary) << "content";
    AddPathAlias_nid_no_patch("/nkwebkit-file-handle", reinterpret_cast<const char*>(file.parent_path().u8string().c_str()));
    const auto contents = [&file] {
        std::ifstream stream(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream), {});
    };
    const String path = Make(("/nkwebkit-file-handle/" + name).c_str());
    const String samePath = Make(("/nkwebkit-file-handle/" + name).c_str());
    const String missing = Make("/nkwebkit-file-handle/none");
    char data[16] = {};

    Storage storage[4];
    FileHandle& handle = *storage[0].Get();
    _ZN7WebCore10FileHandleC1Ev(&handle);
    Require(!handle.path.impl && handle.mode == Read && handle.handle == -1 && !handle.lockMode && handle.shouldLock == 0);
    Require(!_ZNK7WebCore10FileHandlecvbEv(&handle) && !_ZN7WebCore10FileHandle4openEv(&handle));
    Require(_ZN7WebCore10FileHandle4readEPvi(&handle, data, 4) == -1 && _ZN7WebCore10FileHandle5writeEPKvi(&handle, data, 4) == -1);
    Require(!Open(handle, Make(""), Read) && !Open(handle, missing, Read) && handle.path.impl == missing.impl);
    Require(Open(handle, path, Read) && _ZNK7WebCore10FileHandlecvbEv(&handle));
    Require(_ZN7WebCore10FileHandle4readEPvi(&handle, data, 3) == 3 && !std::memcmp(data, "con", 3));
    Require(Open(handle, samePath, Read) && handle.path.impl == path.impl && _ZN7WebCore10FileHandle4openEv(&handle));
    Require(_ZN7WebCore10FileHandle4readEPvi(&handle, data, 16) == 4 && !std::memcmp(data, "tent", 4));
    Require(!_ZN7WebCore10FileHandle4readEPvi(&handle, data, 16));
    Require(Open(handle, samePath, ReadWrite) && handle.path.impl == samePath.impl && handle.mode == ReadWrite);
    Require(_ZN7WebCore10FileHandle5writeEPKvi(&handle, "CO", 2) == 2);

    FileHandle adopted;
    adopted.handle = handle.handle;
    Require(_ZNK7WebCore10FileHandlecvbEv(&adopted) && !_ZN7WebCore10FileHandle4openEv(&adopted));
    Require(_ZN7WebCore10FileHandle4readEPvi(&adopted, data, 1) == -1);
    adopted.handle = -1;

    FileHandle& moved = *storage[1].Get();
    const int descriptor = handle.handle;
    _ZN7WebCore10FileHandleC2EOS0_(&moved, handle);
    Require(!handle.path.impl && handle.handle == -1 && moved.handle == descriptor && moved.mode == ReadWrite);
    _ZN7WebCore10FileHandle5closeEv(&moved);
    Require(moved.handle == -1 && contents() == "COntent");

    FileHandle& locked = *storage[2].Get();
    _ZN7WebCore10FileHandleC1ERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeENS1_9OptionSetINS5_12FileLockModeEEE(&locked, path, Truncate, 6);
    Require(locked.handle == -1 && locked.lockMode == 6 && locked.shouldLock == 1 && locked.mode == Truncate);
    const std::string longText(3000, 'x');
    Require(_ZN7WebCore10FileHandle6printfEPKcz(&locked, "%s-%d-%.2f-%s-%u-%c-%lld", "a", -5, 1.5, "b", 7U, 'z', -9000000000LL));
    Require(_ZN7WebCore10FileHandle6printfEPKcz(&locked, "%s", longText.c_str()));
    Require(contents() == "a--5-1.50-b-7-z--9000000000" + longText);
    FileHandle relocked(std::move(locked));
    Require(relocked.handle != -1 && !relocked.shouldLock && !relocked.lockMode && locked.shouldLock && locked.handle == -1);

    FileHandle& target = *storage[3].Get();
    _ZN7WebCore10FileHandleC1ERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeE(&target, missing, Read);
    Require(target.path.impl == missing.impl && !target.shouldLock);
    Require(&_ZN7WebCore10FileHandleaSEOS0_(&locked, relocked) == &locked);
    Require(locked.handle != -1 && !locked.shouldLock && !locked.lockMode && relocked.handle == -1 && !relocked.path.impl);
    locked.shouldLock = 2;
    locked.lockMode = 1;
    _ZN7WebCore10FileHandleaSEOS0_(&target, locked);
    Require(target.shouldLock == 2 && target.lockMode == 1 && target.path.impl == path.impl && target.mode == Truncate);
    ProgramSdkVersion::Set(0x05000000);
    FileHandle unlocked;
    _ZN7WebCore10FileHandleaSEOS0_(&unlocked, target);
    Require(unlocked.handle != -1 && !unlocked.shouldLock && !unlocked.lockMode && target.handle == -1 && target.shouldLock);
    ProgramSdkVersion::Set(0x08000000);
    _ZN7WebCore10FileHandleaSEOS0_(&target, unlocked);
    Require(!target.shouldLock && !target.lockMode && target.handle != -1);
    target.shouldLock = 1;
    const int closed = target.handle;
    _ZN7WebCore10FileHandle5closeEv(&target);
    Require(closed != -1 && target.handle == closed && close_nid_postfix(closed) == -1);
    target.handle = -1;

    FileHandle replacement;
    Require(Open(handle, path, Read) && Open(replacement, path, Read));
    const int replaced = handle.handle;
    const int kept = replacement.handle;
    _ZN7WebCore10FileHandleaSEOS0_(&handle, replacement);
    Require(handle.handle == kept && replaced != kept && close_nid_postfix(replaced) == -1);

    for (Storage& object : storage) _ZN7WebCore10FileHandleD1Ev(object.Get());
    Require(close_nid_postfix(kept) == -1);
    _ZN7WebCore10FileHandleC2Ev(&handle);
    Require(Open(handle, path, Read));
    const int last = handle.handle;
    _ZN7WebCore10FileHandleD2Ev(&handle);
    Require(last != -1 && close_nid_postfix(last) == -1);
    std::filesystem::remove(file);
    TestUnreachableObjects();
    ProgramSdkVersion::Set(0x09000000);
}
