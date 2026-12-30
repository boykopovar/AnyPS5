#pragma once

#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace BlobSupport {

inline NKWebKit::WtfAbi::String Text(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

inline std::string Chars(const NKWebKit::WtfAbi::StringImpl* string) {
    std::string text;
    if (!string) return text;
    const auto view = NKWebKit::WtfAbi::ViewOf(string);
    for (unsigned index = 0; index < view.length; ++index) text.push_back(static_cast<char>(NKWebKit::WtfAbi::CodeUnitAt(view, index)));
    return text;
}

struct Address {
    NKWebKit::NetworkAbi::URL url;

    explicit Address(std::string_view address) {
        const NKWebKit::WtfAbi::URL base{};
        const auto text = Text(address);
        _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url.value, &base, &text, nullptr);
    }
    operator const NKWebKit::WtfAbi::URL*() const { return &url.value; }
};

struct Parts {
    NKWebKit::WtfAbi::GrowableVector<NKWebKit::BlobAbi::BlobPart> vector;

    Parts& Data(std::string_view text) {
        NKWebKit::BlobAbi::BlobPart part;
        part.data.Append(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
        vector.Append(std::move(part));
        return *this;
    }
    Parts& Blob(std::string_view address) {
        NKWebKit::BlobAbi::BlobPart part;
        part.type = NKWebKit::BlobAbi::BlobPartType::Blob;
        part.url = Address(address).url;
        vector.Append(std::move(part));
        return *this;
    }
};

inline NKWebKit::BlobAbi::BlobItem FileItem(const std::string& path, const std::string& replacementPath, std::int64_t offset, std::int64_t length) {
    const auto name = Text(path);
    const auto replacement = replacementPath.empty() ? NKWebKit::WtfAbi::String{} : Text(replacementPath);
    NKWebKit::BlobAbi::BlobItem item;
    item.type = NKWebKit::WebCoreAbi::kBlobDataItemFile;
    item.file.data = _ZN7WebCore21BlobDataFileReference6createERKN3WTF6StringES4_(&name, &replacement).ptr;
    _ZN7WebCore21BlobDataFileReference26startTrackingModificationsEv(item.file.data);
    item.offset = offset;
    item.length = length;
    return item;
}

struct ProgramBlobs {
    NKWebKit::BlobAbi::ProgramRegistry base{};
    void* implementation{nullptr};
    unsigned long long size{0};
    std::vector<std::string> asked;
    bool isAskedOnMainThread{true};

    void Use(std::uint32_t version) {
        static const NKWebKit::BlobAbi::ProgramRegistryVtable<6> before600{{}, BlobSize, nullptr, Implementation};
        static const NKWebKit::BlobAbi::ProgramRegistryVtable<8> from600{{}, BlobSize, nullptr, Implementation};
        ProgramSdkVersion::Set(version);
        base.vtable = version && version < 0x06000000 ? static_cast<const void*>(&before600) : &from600;
    }

    static ProgramBlobs& Of(NKWebKit::BlobAbi::ProgramRegistry* self) { return *reinterpret_cast<ProgramBlobs*>(self); }
    static unsigned long long APS5_VABI BlobSize(NKWebKit::BlobAbi::ProgramRegistry* self, const NKWebKit::WtfAbi::URL* url) {
        ProgramBlobs& blobs = Of(self);
        blobs.asked.push_back(Chars(url->impl));
        if (!_ZN3WTF12isMainThreadEv()) blobs.isAskedOnMainThread = false;
        return blobs.implementation ? _ZN7WebCore16BlobRegistryImpl8blobSizeERKN3WTF3URLE(blobs.implementation, url) : blobs.size;
    }
    static void* APS5_VABI Implementation(NKWebKit::BlobAbi::ProgramRegistry* self) { return Of(self).implementation; }
};

struct ProgramStrategies {
    NKWebKit::WebCoreAbi::PlatformStrategies base{};
    ProgramBlobs blobs;
    unsigned created{0};

    ProgramStrategies() {
        static const NKWebKit::WebCoreAbi::PlatformStrategiesVtable vtable{{}, nullptr, nullptr, nullptr, CreateBlobRegistry};
        base.vtable = &vtable;
    }
    void Register() { _ZN7WebCore21setPlatformStrategiesEPNS_18PlatformStrategiesE(&base); }

    static void* APS5_VABI CreateBlobRegistry(NKWebKit::WebCoreAbi::PlatformStrategies* self) {
        auto& strategies = *reinterpret_cast<ProgramStrategies*>(self);
        ++strategies.created;
        return &strategies.blobs;
    }
};

class Folder {
public:
    explicit Folder(const std::string& name) : m_guest("/" + name), m_host(std::filesystem::current_path() / (name + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        if (!std::filesystem::create_directory(m_host)) throw std::runtime_error("cannot create the test folder");
        const auto host = m_host.u8string();
        AddPathAlias_nid_no_patch(m_guest.c_str(), reinterpret_cast<const char*>(host.c_str()));
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    ~Folder() {
        std::error_code ignored;
        std::filesystem::remove_all(m_host, ignored);
    }

    std::string Guest(const std::string& name) const { return m_guest + "/" + name; }
    void Write(const std::string& name, std::string_view content) const { std::ofstream(m_host / name, std::ios::binary) << content; }
    bool Has(const std::string& name) const { return std::filesystem::exists(m_host / name); }
    std::string Read(const std::string& name) const {
        std::ifstream file(m_host / name, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), {}};
    }

private:
    std::string m_guest;
    std::filesystem::path m_host;
};

class Registry {
public:
    Registry() {
        std::memset(m_storage, Filler, sizeof(m_storage));
        _ZN7WebCore16BlobRegistryImplC1Ev(m_storage);
    }
    Registry(const Registry& other) {
        std::memset(m_storage, Filler, sizeof(m_storage));
        _ZN7WebCore16BlobRegistryImplC1ERKS0_(m_storage, other.m_storage);
    }
    Registry& operator=(const Registry&) = delete;
    ~Registry() { _ZN7WebCore16BlobRegistryImplD1Ev(m_storage); }

    void* Get() { return m_storage; }
    bool IsUntouchedFrom(std::size_t offset) const {
        return std::all_of(m_storage + offset, m_storage + sizeof(m_storage), [](unsigned char value) { return value == Filler; });
    }
    void* Find(std::string_view address) const { return _ZNK7WebCore16BlobRegistryImpl18getBlobDataFromURLERKN3WTF3URLE(m_storage, Address(address)); }
    unsigned long long SizeOf(std::string_view address) { return _ZN7WebCore16BlobRegistryImpl8blobSizeERKN3WTF3URLE(m_storage, Address(address)); }
    void Unregister(std::string_view address) { _ZN7WebCore16BlobRegistryImpl17unregisterBlobURLERKN3WTF3URLE(m_storage, Address(address)); }
    void Register(std::string_view address, Parts& parts, std::string_view type) {
        const auto contentType = Text(type);
        _ZN7WebCore16BlobRegistryImpl15registerBlobURLERKN3WTF3URLEONS1_6VectorINS_8BlobPartELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEERKNS1_6StringE(m_storage, Address(address), &parts.vector, &contentType);
    }
    void Register(std::string_view address, std::string_view data) {
        Parts parts;
        Register(address, parts.Data(data), "text/plain");
    }
    void RegisterCopy(std::string_view address, std::string_view source) { _ZN7WebCore16BlobRegistryImpl15registerBlobURLERKN3WTF3URLES4_(m_storage, Address(address), Address(source)); }
    void RegisterSlice(std::string_view address, std::string_view source, long long start, long long end) {
        _ZN7WebCore16BlobRegistryImpl23registerBlobURLForSliceERKN3WTF3URLES4_xx(m_storage, Address(address), Address(source), start, end);
    }

private:
    static constexpr unsigned char Filler = 0xA5;

    alignas(8) unsigned char m_storage[48];
};

}  // namespace BlobSupport
