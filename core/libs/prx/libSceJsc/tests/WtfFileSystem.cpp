#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceJsc/libSceJsc.hpp"

#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

constexpr int GuestEbadf = 9;
constexpr int GuestEinval = 22;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF file system check failed at line %d\n", line);
        std::abort();
    }
}

void CheckBuffer(const char* buffer, const char* expected, int count, int line) {
    Check(std::memcmp(buffer, expected, count) == 0, line);
    for (int i = count; i < 16; ++i) Check(buffer[i] == 'x', line);
}

int ReadFromFile(int handle, char* data, int length) {
    return _ZN3WTF14FileSystemImpl12readFromFileEiPci(handle, data, length);
}

void TestReadsInOrder(const std::string& path) {
    const int handle = open_nid_postfix(path.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Check(handle >= 0, __LINE__);
    char buffer[16];
    std::memset(buffer, 'x', sizeof(buffer));
    Check(ReadFromFile(handle, buffer, 4) == 4, __LINE__);
    Check(std::memcmp(buffer, "0123x", 5) == 0, __LINE__);
    Check(ReadFromFile(handle, buffer, sizeof(buffer)) == 6, __LINE__);
    Check(std::memcmp(buffer, "456789", 6) == 0, __LINE__);
    Check(ReadFromFile(handle, buffer, sizeof(buffer)) == 0, __LINE__);
    Check(ReadFromFile(handle, buffer, 0) == 0, __LINE__);
    Check(lseek_nid_postfix(handle, 2, 0) == 2, __LINE__);
    std::memset(buffer, 'x', sizeof(buffer));
    Check(ReadFromFile(handle, buffer, 3) == 3, __LINE__);
    Check(std::memcmp(buffer, "234x", 4) == 0, __LINE__);
    Check(close_nid_postfix(handle) == 0, __LINE__);
}

void TestFailures(const std::string& path) {
    char buffer[4] = {'x', 'x', 'x', 'x'};
    *__error_nid_postfix() = 0;
    Check(ReadFromFile(-1, buffer, sizeof(buffer)) == -1, __LINE__);
    Check(*__error_nid_postfix() == GuestEbadf, __LINE__);
    const int handle = open_nid_postfix(path.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Check(handle >= 0, __LINE__);
    *__error_nid_postfix() = 0;
    Check(ReadFromFile(handle, buffer, -1) == -1, __LINE__);
    Check(*__error_nid_postfix() == GuestEinval, __LINE__);
    Check(std::memcmp(buffer, "xxxx", 4) == 0, __LINE__);
    Check(close_nid_postfix(handle) == 0, __LINE__);
    *__error_nid_postfix() = 0;
    Check(ReadFromFile(handle, buffer, sizeof(buffer)) == -1, __LINE__);
    Check(*__error_nid_postfix() == GuestEbadf, __LINE__);
    const int writer = open_nid_postfix(path.c_str(), SCE_KERNEL_O_WRONLY, 0);
    Check(writer >= 0, __LINE__);
    *__error_nid_postfix() = 0;
    Check(ReadFromFile(writer, buffer, sizeof(buffer)) == -1, __LINE__);
    Check(*__error_nid_postfix() == GuestEbadf, __LINE__);
    Check(std::memcmp(buffer, "xxxx", 4) == 0, __LINE__);
    Check(close_nid_postfix(writer) == 0, __LINE__);
}

void TestDuplicateOffset(const std::string& path) {
    const int handle = open_nid_postfix(path.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Check(handle >= 0, __LINE__);
    const int duplicate = dup_nid_postfix(handle);
    Check(duplicate >= 0, __LINE__);
    Check(duplicate != handle, __LINE__);
    char buffer[16];
    std::memset(buffer, 'x', sizeof(buffer));
    Check(ReadFromFile(handle, buffer, 2) == 2, __LINE__);
    CheckBuffer(buffer, "01", 2, __LINE__);
    std::memset(buffer, 'x', sizeof(buffer));
    Check(ReadFromFile(duplicate, buffer, 3) == 3, __LINE__);
    CheckBuffer(buffer, "234", 3, __LINE__);
    std::memset(buffer, 'x', sizeof(buffer));
    Check(ReadFromFile(handle, buffer, 1) == 1, __LINE__);
    CheckBuffer(buffer, "5", 1, __LINE__);
    std::memset(buffer, 'x', sizeof(buffer));
    Check(ReadFromFile(duplicate, buffer, 2) == 2, __LINE__);
    CheckBuffer(buffer, "67", 2, __LINE__);
    Check(close_nid_postfix(handle) == 0, __LINE__);
    std::memset(buffer, 'x', sizeof(buffer));
    Check(ReadFromFile(duplicate, buffer, 2) == 2, __LINE__);
    CheckBuffer(buffer, "89", 2, __LINE__);
    std::memset(buffer, 'x', sizeof(buffer));
    Check(ReadFromFile(duplicate, buffer, sizeof(buffer)) == 0, __LINE__);
    CheckBuffer(buffer, "", 0, __LINE__);
    const int independent = open_nid_postfix(path.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Check(independent >= 0, __LINE__);
    std::memset(buffer, 'x', sizeof(buffer));
    Check(ReadFromFile(independent, buffer, 2) == 2, __LINE__);
    CheckBuffer(buffer, "01", 2, __LINE__);
    Check(close_nid_postfix(independent) == 0, __LINE__);
    Check(close_nid_postfix(duplicate) == 0, __LINE__);
}

struct TestCString {
    Jsc::WtfAbi::CStringBuffer header;
    char data[256];
};

Jsc::WtfAbi::CString MakeCString(TestCString& storage, const std::string& text) {
    Check(text.size() < sizeof(storage.data), __LINE__);
    storage.header = {1, text.size()};
    std::memcpy(storage.data, text.c_str(), text.size() + 1);
    return {&storage.header};
}

Jsc::WtfAbi::OptionalInt32 DeviceId(const std::string& path) {
    TestCString storage{};
    const Jsc::WtfAbi::CString string = MakeCString(storage, path);
    return _ZN3WTF14FileSystemImpl15getFileDeviceIdERKNS_7CStringE(&string);
}

std::int32_t GuestDevice(const std::string& path) {
    FileStat status{};
    Check(stat_nid_postfix(path.c_str(), &status) == 0, __LINE__);
    return static_cast<std::int32_t>(status.st_dev);
}

using Jsc::WtfAbi::String;

String Narrow(std::string_view text) {
    return _ZN3WTF10StringImpl20createWithoutCopyingEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

String Wide(const char16_t* text) {
    String result;
    _ZN3WTF6StringC1EPKDs(&result, text);
    return result;
}

void CheckPath(const String& path, const String& component, std::u16string_view expected, bool is8Bit, int line) {
    const String result = _ZN3WTF14FileSystemImpl24pathByAppendingComponentERKNS_6StringES3_(&path, &component);
    Check(result.impl && result.impl->length == expected.size(), line);
    Check(((result.impl->hashAndFlags & Jsc::WtfAbi::StringImplFlag8Bit) != 0) == is8Bit, line);
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const char16_t unit = is8Bit ? static_cast<const unsigned char*>(result.impl->data)[i] : static_cast<const char16_t*>(result.impl->data)[i];
        Check(unit == expected[i], line);
    }
}

void TestPathByAppendingComponent() {
    ProgramSdkVersion::Set(0x06000000u);
    const String path = Narrow("/app0");
    const String component = Narrow("dir");
    constexpr char16_t isolated[] = {0xd800, 0};
    const auto baseWithNul = Narrow({"a\0b", 3});
    const auto componentWithNul = Narrow({"d\0e", 3});
    CheckPath(path, component, u"/app0/dir", true, __LINE__);
    CheckPath(Narrow("/app0/"), component, u"/app0/dir", true, __LINE__);
    CheckPath(Narrow("/app0//"), component, u"/app0//dir", true, __LINE__);
    CheckPath(Narrow("a\\"), Narrow("../b"), u"a\\/../b", true, __LINE__);
    CheckPath(Narrow("root"), Narrow("C:/dir"), u"root/C:/dir", true, __LINE__);
    CheckPath(path, Narrow(""), u"/app0/", true, __LINE__);
    CheckPath(Narrow("root/"), String{}, u"root/", true, __LINE__);
    CheckPath(Narrow("caf\xe9"), Wide(u"\u96ea"), u"caf\u00e9/\u96ea", false, __LINE__);
    CheckPath(Wide(u"\u96ea/"), Narrow("caf\xe9"), u"\u96ea/caf\u00e9", false, __LINE__);
    CheckPath(Wide(u"\U0001f600"), Narrow("dir"), u"\U0001f600/dir", false, __LINE__);

    for (auto sdk : {0x02000000u, 0x05ffffffu}) {
        ProgramSdkVersion::Set(sdk);
        CheckPath(path, path, u"/app0//app0", true, __LINE__);
        CheckPath(Narrow("/app0//"), Narrow("/dir"), u"/app0///dir", true, __LINE__);
        CheckPath(Narrow(""), component, u"/dir", true, __LINE__);
        CheckPath(String{}, String{}, u"/", true, __LINE__);
        CheckPath(String{}, component, u"/dir", true, __LINE__);
        CheckPath(Wide(u"root"), Wide(u"leaf"), u"root/leaf", false, __LINE__);
        CheckPath(Narrow("caf\xe9"), component, u"caf\u00e9/dir", true, __LINE__);
        CheckPath(baseWithNul, componentWithNul, {u"a\0b/d\0e", 7}, true, __LINE__);
        CheckPath(path, Wide(isolated), {u"/app0/\xd800", 7}, false, __LINE__);
    }

    for (auto sdk : {0x06000000u, 0x09000000u, 0u}) {
        ProgramSdkVersion::Set(sdk);
        CheckPath(path, path, u"/app0", true, __LINE__);
        CheckPath(Narrow("/app0//"), Narrow("/dir"), u"/dir", true, __LINE__);
        CheckPath(Narrow(""), component, u"dir", true, __LINE__);
        CheckPath(String{}, String{}, u"", true, __LINE__);
        CheckPath(String{}, component, u"dir", true, __LINE__);
        CheckPath(Wide(u"root"), Wide(u"leaf"), u"root/leaf", true, __LINE__);
        CheckPath(Narrow("caf\xe9"), component, u"caf\u00e9/dir", false, __LINE__);
        CheckPath(baseWithNul, componentWithNul, u"a/d", true, __LINE__);
        CheckPath(path, Wide(u"\xdc00"), u"/app0/\ufffd", false, __LINE__);
        CheckPath(path, Wide(u"\xd800x"), u"/app0/\ufffdx", false, __LINE__);
        CheckPath(Wide(u"\xdc00"), component, u"\ufffd/dir", false, __LINE__);
        String beforeNul;
        _ZN3WTF6String6appendEPKDsj(&beforeNul, u"\xd800\0x", 3);
        CheckPath(beforeNul, component, u"\ufffd/dir", false, __LINE__);
        const auto invalid = Wide(isolated);
        String afterNul;
        _ZN3WTF6String6appendEPKDsj(&afterNul, u"a\0\xd800", 3);
        CheckPath(afterNul, component, u"a/dir", true, __LINE__);
        CheckPath(invalid, path, u"/app0", true, __LINE__);
        Check(!_ZN3WTF14FileSystemImpl24pathByAppendingComponentERKNS_6StringES3_(&invalid, &component).impl, __LINE__);
        Check(!_ZN3WTF14FileSystemImpl24pathByAppendingComponentERKNS_6StringES3_(&path, &invalid).impl, __LINE__);
    }
    Check(path.impl->refCount == 2 && component.impl->refCount == 2, __LINE__);
}

void TestPathGuestReads() {
    const auto append = _ZN3WTF14FileSystemImpl24pathByAppendingComponentERKNS_6StringES3_;
    const String valid = Narrow("base");
    const auto* unreadable = reinterpret_cast<const String*>(std::uintptr_t{0x10});
    const auto faults = [&](const String* path, const String* component) {
        try {
            append(path, component);
        } catch (const GuestFaultError&) {
            return true;
        }
        return false;
    };
    Check(faults(nullptr, &valid) && faults(&valid, nullptr), __LINE__);
    Check(faults(unreadable, &valid) && faults(&valid, unreadable), __LINE__);
    String badHeader{reinterpret_cast<Jsc::WtfAbi::StringImpl*>(std::uintptr_t{0x10})};
    Check(faults(&badHeader, &valid) && faults(&valid, &badHeader), __LINE__);
    badHeader.impl = nullptr;
    auto badData = Narrow("bad");
    const void* saved = badData.impl->data;
    badData.impl->data = reinterpret_cast<const void*>(std::uintptr_t{0x10});
    Check(faults(&badData, &valid) && faults(&valid, &badData), __LINE__);
    const auto exceedsLimit = [&](const String& path, const String& component) {
        try {
            append(&path, &component);
        } catch (const std::length_error&) {
            return true;
        }
        return false;
    };
    const auto savedLength = badData.impl->length;
    const auto savedFlags = badData.impl->hashAndFlags;
    for (auto sdk : {0u, 0x06000000u, 0x09000000u}) {
        ProgramSdkVersion::Set(sdk);
        for (bool narrow : {false, true}) {
            badData.impl->hashAndFlags = narrow ? savedFlags : savedFlags & ~Jsc::WtfAbi::StringImplFlag8Bit;
            badData.impl->length = sdk == 0x09000000u && narrow ? 0x3fffffffu : 0x2aaaaaaau;
            Check(faults(&badData, &valid), __LINE__);
            ++badData.impl->length;
            Check(exceedsLimit(badData, valid) && exceedsLimit(valid, badData), __LINE__);
        }
    }
    ProgramSdkVersion::Set(0x05000000u);
    Check(faults(&badData, &valid), __LINE__);
    badData.impl->hashAndFlags = savedFlags;
    badData.impl->length = savedLength;
    badData.impl->data = saved;
}

void TestDeviceId(const std::string& directory) {
    const std::string file = directory + "/digits.bin";
    const std::string nested = directory + "/nested/other.bin";
    const Jsc::WtfAbi::OptionalInt32 fileDevice = DeviceId(file);
    Check(fileDevice.hasValue, __LINE__);
    Check(fileDevice.value == GuestDevice(file), __LINE__);
    const Jsc::WtfAbi::OptionalInt32 nestedDevice = DeviceId(nested);
    Check(nestedDevice.hasValue, __LINE__);
    Check(nestedDevice.value == GuestDevice(nested), __LINE__);
    Check(nestedDevice.value == fileDevice.value, __LINE__);
    const Jsc::WtfAbi::OptionalInt32 directoryDevice = DeviceId(directory);
    Check(directoryDevice.hasValue, __LINE__);
    Check(directoryDevice.value == GuestDevice(directory), __LINE__);
    Check(!DeviceId(directory + "/missing.bin").hasValue, __LINE__);
    Check(!DeviceId("").hasValue, __LINE__);
    const Jsc::WtfAbi::CString nullString{nullptr};
    Check(!_ZN3WTF14FileSystemImpl15getFileDeviceIdERKNS_7CStringE(&nullString).hasValue, __LINE__);
}

} // namespace

int main() {
    const auto root = std::filesystem::current_path() / ("jsc-read-from-file-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Check(std::filesystem::create_directory(root), __LINE__);
    {
        std::ofstream file(root / "digits.bin", std::ios::binary);
        file << "0123456789";
    }
    Check(std::filesystem::create_directory(root / "nested"), __LINE__);
    {
        std::ofstream file(root / "nested" / "other.bin", std::ios::binary);
        file << "x";
    }
    const auto hostPath = root.u8string();
    AddPathAlias_nid_no_patch("/jsc-read-from-file", reinterpret_cast<const char*>(hostPath.c_str()));
    const std::string path = "/jsc-read-from-file/digits.bin";
    TestReadsInOrder(path);
    TestFailures(path);
    TestDuplicateOffset(path);
    TestDeviceId("/jsc-read-from-file");
    std::filesystem::remove_all(root);
    TestPathByAppendingComponent();
    TestPathGuestReads();
    return 0;
}
