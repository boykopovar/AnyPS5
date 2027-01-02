#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/FormData.hpp"
#include "prx/libSceNKWebKit/tests/CutGuest.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace {

using NKWebKit::WebCoreAbi::FormData;
using NKWebKit::WebCoreAbi::FormDataElement;
using NKWebKit::WebCoreAbi::OptionalWallTime;
using NKWebKit::WtfAbi::String;
using FormDataRef = WebCore::Ref<FormData>;

std::uint32_t version;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "form data file check failed at line %d for program %08x\n", line, version);
    std::fflush(stderr);
    std::_Exit(1);
}
#define Require(value) Check((value), __LINE__)

constexpr std::uint32_t BytesElement = 0;
constexpr std::uint32_t FileElement = 1;
constexpr std::int64_t ToEndOfFile = -1;

constexpr auto lengthOf = &_ZNK7WebCore8FormData13lengthInBytesEv;
constexpr auto appendFileRange = &_ZN7WebCore8FormData15appendFileRangeERKN3WTF6StringExxNS1_8OptionalINS1_8WallTimeEEE;

bool IsBefore600() { return version && version < 0x06000000; }

String Text(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

FormDataRef NewForm() { return _ZN7WebCore8FormData6createEv(); }

void AppendData(const FormDataRef& formData, std::string_view data) {
    _ZN7WebCore8FormData10appendDataEPKvm(formData.m_ptr, data.data(), data.size());
}

void AppendFile(const FormDataRef& formData, const String& path, std::int64_t start, std::int64_t length, std::optional<double> time = std::nullopt) {
    NKWebKit::AppendFileRange(*formData.m_ptr, path.impl, start, length, time);
}

const FormDataElement& ElementOf(const FormData& formData, unsigned index) {
    Require(index < formData.elements.size);
    return formData.elements.buffer[index];
}

template<typename TValue>
TValue Read(const FormDataElement& element, std::size_t offset) {
    TValue value;
    std::memcpy(&value, reinterpret_cast<const char*>(&element) + offset, sizeof(value));
    return value;
}

void RequireFile(const FormDataElement& element, const void* name, std::int64_t start, std::int64_t length, std::optional<double> time) {
    const std::size_t flagOffset = IsBefore600() ? 24 : 32;
    const std::size_t timeOffset = IsBefore600() ? 32 : 24;
    Require(Read<std::uint8_t>(element, 40) == FileElement && Read<const void*>(element, 0) == name);
    Require(Read<std::int64_t>(element, 8) == start && Read<std::int64_t>(element, 16) == length);
    Require(Read<std::uint8_t>(element, flagOffset) == (time ? 1 : 0) && (!time || Read<double>(element, timeOffset) == *time));
}

class Folder {
public:
    Folder() : m_host(std::filesystem::current_path() / ("nkwebkit-form-files-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        if (!std::filesystem::create_directory(m_host)) throw std::runtime_error("cannot create the test folder");
        const auto host = m_host.u8string();
        AddPathAlias_nid_no_patch("/nkwebkit-form-files", reinterpret_cast<const char*>(host.c_str()));
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    ~Folder() {
        std::error_code ignored;
        std::filesystem::remove_all(m_host, ignored);
    }

    static std::string Guest(const std::string& name) { return "/nkwebkit-form-files/" + name; }
    void Write(const std::string& name, std::string_view content) const { std::ofstream(m_host / name, std::ios::binary) << content; }

private:
    std::filesystem::path m_host;
};

void TestAppend() {
    const String path = Text("/none/a");
    {
        const FormDataRef formData = NewForm();
        AppendData(formData, "ab");
        Require(lengthOf(formData.m_ptr) == 2 && formData.m_ptr->hasLengthInBytes);
        AppendFile(formData, path, 3, 40, 1234.5);
        Require(!formData.m_ptr->hasLengthInBytes && lengthOf(formData.m_ptr) == 42 && path.impl->refCount == 4);
        AppendFile(formData, path, -4, 2);
        AppendData(formData, "c");
        AppendFile(formData, path, 0, ToEndOfFile, 0.0);
        Require(lengthOf(formData.m_ptr) == 45 && formData.m_ptr->elements.size == 5 && path.impl->refCount == 8);
        Require(Read<std::uint8_t>(ElementOf(*formData.m_ptr, 0), 40) == BytesElement && Read<std::uint8_t>(ElementOf(*formData.m_ptr, 3), 40) == BytesElement);
        RequireFile(ElementOf(*formData.m_ptr, 1), path.impl, 3, 40, 1234.5);
        RequireFile(ElementOf(*formData.m_ptr, 2), path.impl, -4, 2, std::nullopt);
        RequireFile(ElementOf(*formData.m_ptr, 4), path.impl, 0, ToEndOfFile, 0.0);

        const FormDataRef copy = _ZNK7WebCore8FormData12isolatedCopyEv(formData.m_ptr);
        const auto& copied = ElementOf(*copy.m_ptr, 1);
        Require(copied.storage.file.filename != path.impl);
        RequireFile(copied, copied.storage.file.filename, 3, 40, 1234.5);
        Require(lengthOf(copy.m_ptr) == 45);
    }
    Require(path.impl->refCount == 2);
}

void TestManyFiles() {
    const String path = Text("/none/a");
    {
        const FormDataRef formData = NewForm();
        for (int index = 0; index < 40; ++index) AppendFile(formData, path, index, index + 1, index + 0.5);
        for (unsigned index = 0; index < 40; ++index) RequireFile(ElementOf(*formData.m_ptr, index), path.impl, index, index + 1, index + 0.5);
        Require(formData.m_ptr->elements.size == 40 && path.impl->refCount == 82 && lengthOf(formData.m_ptr) == 820);
    }
    Require(path.impl->refCount == 2);
}

void TestExport() {
    const FormDataRef formData = NewForm();
    const String path = Text("/none/a");
    const OptionalWallTime none;
    const OptionalWallTime time(1234.5);
    if (!IsBefore600()) {
        Require(RefusesGuest([&] { appendFileRange(formData.m_ptr, &path, 0, 1, &none); }) && !formData.m_ptr->elements.size && path.impl->refCount == 2);
        return;
    }
    appendFileRange(formData.m_ptr, &path, 3, 40, &time);
    appendFileRange(formData.m_ptr, &path, -4, 2, &none);
    OptionalWallTime odd(2.5);
    std::memset(static_cast<void*>(&odd), 0x80, 1);
    appendFileRange(formData.m_ptr, &path, 0, 0, &odd);
    RequireFile(ElementOf(*formData.m_ptr, 0), path.impl, 3, 40, 1234.5);
    RequireFile(ElementOf(*formData.m_ptr, 1), path.impl, -4, 2, std::nullopt);
    RequireFile(ElementOf(*formData.m_ptr, 2), path.impl, 0, 0, 2.5);
    Require(lengthOf(formData.m_ptr) == 42 && path.impl->refCount == 8);
    CutGuest<OptionalWallTime> cut;
    Require(RefusesGuest([&] { appendFileRange(formData.m_ptr, nullptr, 0, 1, &none); }) && RefusesGuest([&] { appendFileRange(formData.m_ptr, &path, 0, 1, nullptr); }));
    Require(RefusesGuest([&] { appendFileRange(formData.m_ptr, &path, 0, 1, cut.Get()); }) && formData.m_ptr->elements.size == 3 && path.impl->refCount == 8);
}

void TestLength(const Folder& folder) {
    const auto length = [](const std::string& path) {
        const String name = Text(path);
        const FormDataRef formData = NewForm();
        AppendData(formData, "abc");
        AppendFile(formData, name, 0, ToEndOfFile);
        AppendFile(formData, name, 7, ToEndOfFile);
        AppendFile(formData, name, 0, 5);
        const auto counted = lengthOf(formData.m_ptr);
        Require(formData.m_ptr->hasLengthInBytes && lengthOf(formData.m_ptr) == counted && name.impl->refCount == 8);
        return counted;
    };
    folder.Write("length.txt", std::string(1000, 'x'));
    folder.Write("empty.txt", "");
    FileStat status{};
    Require(stat_nid_postfix(Folder::Guest("").c_str(), &status) == 0);
    Require(length(Folder::Guest("length.txt")) == 2008 && length(Folder::Guest("empty.txt")) == 8 && length(Folder::Guest("missing.txt")) == 8);
    Require(length(Folder::Guest("")) == 8 + (IsBefore600() ? 2 * static_cast<std::uint64_t>(status.st_size) : 0));

    const FormDataRef unnamed = NewForm();
    AppendFile(unnamed, String{}, 0, ToEndOfFile);
    Require(!lengthOf(unnamed.m_ptr));
}

}  // namespace

int main() {
    const Folder folder;
    for (const std::uint32_t program : {0x03000000, 0x05500000, 0x06000000, 0x08600001, 0, 0x09000000, 0x11000000}) {
        version = program;
        ProgramSdkVersion::Set(program);
        TestAppend();
        TestManyFiles();
        TestExport();
        TestLength(folder);
    }
    std::puts("libSceNKWebKit form data file tests passed");
    return 0;
}
